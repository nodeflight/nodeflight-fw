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
Tests for moddesc.py and ../kdl.py: the KDL subset, the validation of
the quantities, of module and peripheral type descriptions and the generated
C declarations.

Run with:
    python3 builddef/lib/moddesc/moddesc_tests.py
"""

import os
import sys
import textwrap
import unittest

import moddesc

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import kdl  # noqa: E402

HEADER = "nodeflight-modules version=2\n"
HEADER_1 = "nodeflight-modules version=1\n"

UNITS_HEADER = "nodeflight-units version=1\n"

UNITS_KDL = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "src", "core", "units.nfunits")

UNITS = [moddesc.Unit("time", "s", "Time.", 1), moddesc.Unit("angle", "rad", "Angle.", 2)]

ADD_F = """
module add_f {
    doc "Adds."
    arg schedule kind=scheduler dir=in {
        doc "Schedule."
    }
    arg a kind=link type=float quantity="x" {
        doc "First."
    }
    arg b kind=link type=float quantity="x" {
        doc "Second."
    }
    output out type=float quantity="x" {
        doc "Sum."
    }
}
"""


PP_HEADER = "nodeflight-peripherals version=1\n"

UART = """
peripheral uart type=serial {
    doc "Serial."
    arg pin_tx kind=pin {
        doc "TX."
    }
    arg dma_tx kind=dma {
        doc "DMA."
    }
}
"""


def describe(text: str) -> list:
    return moddesc.parse_description("t.nfmod", HEADER + textwrap.dedent(text), UNITS)


def describe_units(text: str) -> list:
    return moddesc.parse_units("units.nfunits", UNITS_HEADER + textwrap.dedent(text))


def describe_pp(text: str) -> list:
    return moddesc.parse_peripherals("t.nfperiph", PP_HEADER + textwrap.dedent(text))


class KdlSubset(unittest.TestCase):
    def test_values(self):
        nodes = kdl.parse_kdl("t.nfmod", 'n a "b\\"c" 1 -2.5 1e3 #true k=v; m {\n  c\n}\n')
        self.assertEqual(nodes[0].args, ["a", 'b"c', 1, -2.5, 1000.0, True])
        self.assertEqual(nodes[0].props, {"k": "v"})
        self.assertEqual(nodes[1].children[0].name, "c")

    def test_hex(self):
        nodes = kdl.parse_kdl("t.nfmod", "n 0x08060000 -0x10 0xfF\n")
        self.assertEqual(nodes[0].args, [0x08060000, -16, 255])

    def test_comments(self):
        nodes = kdl.parse_kdl("t.nfmod", "// top\nn 1 // tail\n")
        self.assertEqual([(n.name, n.args) for n in nodes], [("n", [1])])

    def test_rejected(self):
        cases = {
            "/* c */ n": "block comment",
            "/-n": "slashdash",
            "n (u8)1": "type annotation",
            'n #"raw"#': "raw string",
            'n """\nx\n"""': "multi-line string",
            "n #null": "keyword #null",
            "n 0o10": "number 0o10",
            "n 0x1_0": "number 0x1_0",
            "n 1_000": "number 1_000",
            "n \\\n 1": "line continuation",
            'n "a\\u{41}"': "escape",
            'n "a': "Unterminated string",
            "n true": "reserved",
            'n "k"=1': "property key",
            "n k=1 k=2": "Duplicate property k",
        }
        for text, message in cases.items():
            with self.subTest(text=text):
                with self.assertRaises(kdl.KdlError) as cm:
                    kdl.parse_kdl("t.nfmod", text)
                self.assertIn(message, str(cm.exception))


class Units(unittest.TestCase):
    def test_valid(self):
        units = describe_units("""
            unit time symbol="s" {
                doc "Time, in seconds."
            }
            unit acceleration symbol="m/s²" {
                doc "Acceleration."
            }
            """)
        self.assertEqual([(u.name, u.symbol, u.doc) for u in units], [
            ("time", "s", "Time, in seconds."),
            ("acceleration", "m/s²", "Acceleration."),
        ])

    def test_source_tree(self):
        # The quantities of the build: every name a factor of an expression
        units = moddesc.read_units(UNITS_KDL)
        self.assertIn("time", [u.name for u in units])

    def test_rejected(self):
        unit = 'unit time symbol="s" {\n doc "T."\n}\n'
        cases = {
            'unit time {\n doc "T."\n}': "Missing property symbol of unit",
            'unit time symbol="s" scale=1 {\n doc "T."\n}': "Unknown property scale of unit",
            'unit time symbol=1 {\n doc "T."\n}': "Expected string for symbol",
            'unit time symbol=" " {\n doc "T."\n}': "Empty symbol of unit time",
            'unit time symbol="s"': "Expected one doc in unit time",
            'unit time symbol="s" {\n doc "T."\n doc "U."\n}': "Expected one doc in unit time",
            'unit time symbol="s" {\n doc "T."\n range 1\n}': "Unknown node range in unit",
            'unit "a-b" symbol="s" {\n doc "T."\n}': "Invalid name 'a-b'",
            'unit x symbol="s" {\n doc "T."\n}': "Invalid name 'x', one letter is a quantity variable",
            'unit symbol="s" {\n doc "T."\n}': "Expected one string, the name, after unit",
            unit + unit: "[moddesc error]: units.nfunits:5: Duplicate unit time",
            'quantity time {\n doc "T."\n}': "Unknown node quantity, expected unit",
            "": "Missing unit",
        }
        for text, message in cases.items():
            with self.subTest(text=text):
                with self.assertRaises(moddesc.ModdescError) as cm:
                    describe_units(text)
                self.assertIn(message, str(cm.exception))

    def test_header(self):
        with self.assertRaises(moddesc.ModdescError) as cm:
            moddesc.parse_units("units.nfunits", 'unit time symbol="s" {\n doc "T."\n}\n')
        self.assertIn("[moddesc error]: units.nfunits:1: Missing nodeflight-units version=1 first", str(cm.exception))
        with self.assertRaises(moddesc.ModdescError) as cm:
            moddesc.parse_units("units.nfunits", "nodeflight-units version=2\n")
        self.assertIn("Unsupported version 2", str(cm.exception))
        with self.assertRaises(moddesc.ModdescError) as cm:
            moddesc.read_units("missing/units.nfunits")
        self.assertIn("[moddesc error]: missing/units.nfunits: Cannot read", str(cm.exception))

    def test_quantities(self):
        # A module description names the quantities of the units it is validated against
        text = 'module m {\n doc "M."\n arg a kind=link type=float quantity="angle/time" {\n doc "A."\n }\n}'
        describe(text)
        with self.assertRaises(moddesc.ModdescError) as cm:
            moddesc.parse_description("t.nfmod", HEADER + text, UNITS[:1])
        self.assertIn("Unknown quantity 'angle' in 'angle/time'", str(cm.exception))


class Descriptions(unittest.TestCase):
    def test_valid(self):
        (module,) = describe(ADD_F)
        self.assertEqual(module.name, "add_f")
        self.assertEqual(module.doc, "Adds.")
        self.assertEqual(module.args[1].doc, "First.")
        self.assertEqual(module.args[1].node.props["quantity"], "x")
        self.assertEqual([a.sig for a in module.args], [
            ("schedule", "normal", "scheduler", "in"),
            ("a", "normal", "link", "float"),
            ("b", "normal", "link", "float"),
        ])
        self.assertEqual([o.sig for o in module.outputs], [("out", "float")])

    def test_kinds(self):
        (module,) = describe("""
            module m {
                doc "M."
                arg p kind=peripheral type=any optional=#true {
                    doc "P."
                }
                arg s kind=string {
                    doc "S."
                }
                arg c kind=const type=int quantity="1/time" min=1 max=10 default=5 {
                    doc "C."
                }
                arg b kind=const type=bool {
                    doc "B."
                }
                output f type=bool {
                    doc "F."
                }
            }
            """)
        self.assertEqual([a.sig for a in module.args], [
            ("p", "optional", "peripheral", "any"),
            ("s", "normal", "string", "-"),
            ("c", "normal", "const", "int"),
            ("b", "normal", "const", "bool"),
        ])

    def test_rejected(self):
        arg = 'arg a kind=link type=float quantity="x" {\n doc "A."\n}\n'
        cases = {
            "module m {\n" + arg + "}": "Expected one doc in module m",
            'module m {\n doc "M."\n arg a kind=link type=float {\n doc "A."\n }\n}': "Missing property quantity",
            'module m {\n doc "M."\n arg a kind=link type=bool quantity="1" {\n doc "A."\n }\n}':
                "Invalid quantity for bool",
            'module m {\n doc "M."\n arg a kind=link type=float quantity="speed" {\n doc "A."\n }\n}':
                "Unknown quantity 'speed'",
            'module m {\n doc "M."\n output o type=float quantity="x*time" {\n doc "O."\n }\n}':
                "Unbound variable x",
            'module m {\n doc "M."\n output o type=float quantity="1/x" {\n doc "O."\n }\n}':
                "Unbound variable x",
            'module m {\n doc "M."\n output o type=float quantity="x" {\n doc "O."\n }\n'
            ' output p type=float quantity="y/time" {\n doc "P."\n }\n}':
                "Unbound variable y",
            'module m {\n doc "M."\n arg a kind=scheduler type=in {\n doc "A."\n }\n}': "Unknown property type",
            'module m {\n doc "M."\n arg a kind=link type=int quantity="1" min=0.5 {\n doc "A."\n }\n}':
                "Expected integer for min",
            'module m {\n doc "M."\n arg a kind=link type=float quantity="1" default=1 {\n doc "A."\n }\n}':
                "Unknown property default",
            'module m {\n doc "M."\n arg a kind=const type=float quantity="1" max=1 default=2 {\n doc "A."\n }\n}':
                "outside min to max",
            'module m {\n doc "M."\n arg a kind=link type=bool downsample=1 {\n doc "A."\n }\n}':
                "Expected #true or #false for downsample",
            'module m {\n doc "M."\n arg a kind=const type=bool downsample=#true {\n doc "A."\n }\n}':
                "Unknown property downsample",
            'module m {\n doc "M."\n output o type=bool downsample=#true {\n doc "O."\n }\n}':
                "Unknown property downsample",
            'module m {\n doc "M."\n arg a kind=scheduler dir=in rate=100 {\n doc "A."\n }\n}':
                "Invalid rate for dir=in",
            'module m {\n doc "M."\n arg a kind=scheduler dir=out rate=0 {\n doc "A."\n }\n}':
                "Invalid rate 0, expected more than 0",
            'module m {\n doc "M."\n arg a kind=scheduler dir=out rate="100" {\n doc "A."\n }\n}':
                "Expected number for rate",
            'module m {\n doc "M."\n arg a kind=link type=bool rate=100 {\n doc "A."\n }\n}':
                "Unknown property rate",
            'module m {\n doc "M."\n output o type=float quantity="1" {\n doc "O."\n }\n' + arg + "}":
                "Invalid order",
            'module m {\n doc "M."\n' + arg + arg + "}": "Duplicate arg a",
            'thing m': "Unknown node thing",
        }
        for text, message in cases.items():
            with self.subTest(text=text):
                with self.assertRaises(moddesc.ModdescError) as cm:
                    describe(text)
                self.assertIn(message, str(cm.exception))

    def test_marks(self):
        """The marks downsample and rate are in the description, and only the rate is in the C header."""
        (module,) = describe("""
            module m {
                doc "M."
                arg fast kind=scheduler dir=out rate=8000 {
                    doc "F."
                }
                arg slow kind=scheduler dir=out optional=#true rate=111.1 {
                    doc "S."
                }
                arg own kind=scheduler dir=out {
                    doc "O."
                }
                arg in kind=link type=bool downsample=#true {
                    doc "I."
                }
            }
            """)
        self.assertEqual(module.args[3].node.props["downsample"], True)
        header = moddesc.generate_header("m.nfmod", [module])
        self.assertIn("#define M_ARG_IN 3\n#define M_RATE_FAST 8000.0f\n#define M_RATE_SLOW 111.1f\n", header)
        self.assertNotIn("M_RATE_OWN", header)

    def test_list(self):
        """The last argument may be a list of links."""
        module = 'module m {{\n doc "M."\n{}}}'
        arg = 'arg {} kind=link type={} list=0 {{\n doc "A."\n }}\n'
        for least, mode, c_mode in (("0", "list", "LIST"), ("1", "list_nonempty", "LIST_NONEMPTY")):
            (m,) = describe(module.format(arg.format("in", "bool").replace("list=0", "list=" + least)))
            self.assertEqual(m.args[0].sig, ("in", mode, "link", "bool"))
            self.assertIn(f'.name = "in", .mode = MD_ARG_MODE_{c_mode}, .type = MD_ARG_TYPE_LINK, '
                          '.subtype = LK_TYPE_BOOL }', moddesc.generate_source("m.nfmod", [m], "m_md.h"))
        for body, message in ((arg.format("a", "bool") + arg.format("b", "bool"), "Invalid arg after list a"),
                              (arg.format("a", "bool optional=#true"), "Invalid optional beside list"),
                              (arg.format("a", "bool").replace("link", "const"), "Unknown property list"),
                              (arg.format("a", "bool").replace("list=0", "list=2"), "Expected 0 or 1 for list"),
                              (arg.format("a", "bool").replace("list=0", "list=#true"), "Expected 0 or 1 for list")):
            with self.subTest(body=body):
                with self.assertRaises(moddesc.ModdescError) as cm:
                    describe(module.format(body))
                self.assertIn(message, str(cm.exception))
        with self.assertRaises(moddesc.ModdescError) as cm:
            moddesc.parse_description("t.nfmod", HEADER_1 + module.format(arg.format("a", "bool")), UNITS)
        self.assertIn("Unknown property list", str(cm.exception))

    def test_version_2(self):
        """The type arming, class and warning, each alone and together; all of them are errors in version 1."""
        out = "output o type=arming {\n doc \"O.\"\n }\n"
        link = "arg a kind=link type=arming optional=#true {\n doc \"A.\"\n }\n"
        for head, expected in (("", (None, None)), ("class dangerous\n", ("dangerous", None)),
                               ('warning "Starts."\n', (None, "Starts.")),
                               ('class "dangerous"\nwarning "Starts."\n', ("dangerous", "Starts."))):
            with self.subTest(head=head):
                text = 'module m {\n doc "M."\n' + head + link + out + "}"
                (module,) = describe(text)
                self.assertEqual((module.module_class, module.warning), expected)
                self.assertEqual(module.args[0].sig, ("a", "optional", "link", "arming"))
                self.assertEqual(module.outputs[0].sig, ("o", "arming"))
        source = moddesc.generate_source("m.nfmod", [module], "m_md.h")
        self.assertIn(".type = MD_ARG_TYPE_LINK, .subtype = LK_TYPE_ARMING }", source)
        self.assertIn('{ .name = "o", .type = LK_TYPE_ARMING }', source)
        for body, message in ((link, "Invalid type arming, expected one of float, bool, int"),
                              (out, "Invalid type arming"), ("class dangerous\n", "Unknown node class"),
                              ('warning "W."\n', "Unknown node warning")):
            with self.subTest(body=body):
                with self.assertRaises(moddesc.ModdescError) as cm:
                    moddesc.parse_description("t.nfmod", HEADER_1 + 'module m {\n doc "M."\n' + body + "}", UNITS)
                self.assertIn(message, str(cm.exception))
        # Version 1 stays readable
        self.assertEqual(len(moddesc.parse_description("t.nfmod", HEADER_1 + ADD_F, UNITS)), 1)

    def test_privileged(self):
        """The property of a module of version 2, false without it."""
        text = 'module m%s {\n doc "M."\n}'
        for prop, expected in (("", False), (" privileged=#false", False), (" privileged=#true", True)):
            with self.subTest(prop=prop):
                (module,) = describe(text % prop)
                self.assertEqual(module.privileged, expected)
                self.assertIn(f"    .privileged = {str(expected).lower()}\n",
                              moddesc.generate_source("m.nfmod", [module], "m_md.h"))
        for header, prop, message in ((HEADER_1, "privileged=#true", "Unknown property privileged of module"),
                                      (None, "privileged=1", "Expected #true or #false for privileged"),
                                      (None, "other=#true", "Unknown property other of module")):
            with self.subTest(prop=prop, header=header):
                with self.assertRaises(moddesc.ModdescError) as cm:
                    if header:
                        moddesc.parse_description("t.nfmod", header + text % f" {prop}", UNITS)
                    else:
                        describe(text % f" {prop}")
                self.assertIn(message, str(cm.exception))

    def test_instance(self):
        """The property of a string that names an instance of another module of the file, of version 2."""
        text = ('module m {\n doc "M."\n}\nmodule part {\n doc "P."\n arg m kind=%s {\n doc "M."\n }\n}')
        plain = moddesc.generate_source("m.nfmod", describe(text % "string"), "m_md.h")
        modules = describe(text % "string instance=m")
        self.assertEqual(modules[1].args[0].node.props["instance"], "m")
        self.assertEqual(moddesc.generate_source("m.nfmod", modules, "m_md.h"), plain)
        for header, arg, message in ((HEADER_1, "string instance=m", "Unknown property instance of arg"),
                                     (None, "string instance=1", "Expected string for instance"),
                                     (None, "string instance=n", "Invalid instance n, expected another module"),
                                     (None, "string instance=part", "Invalid instance part, expected another module"),
                                     (None, "string instance=m optional=#true", "Invalid optional beside instance"),
                                     (None, "link type=int instance=m", "Unknown property instance of arg")):
            with self.subTest(arg=arg, header=header):
                with self.assertRaises(moddesc.ModdescError) as cm:
                    if header:
                        moddesc.parse_description("t.nfmod", header + text % arg, UNITS)
                    else:
                        describe(text % arg)
                self.assertIn(message, str(cm.exception))

    def test_instance_order(self):
        """A module that names an instance has no line that has to stand early."""
        part = 'module %s {\n doc "P."\n arg m kind=string instance=%s {\n doc "M."\n }\n%s}\n'
        schedule = ' arg s kind=scheduler dir=in {\n doc "S."\n }\n'
        for text, message in ((part % ("part", "m", schedule), "Invalid dir=in in a module with instance"),
                              (part % ("part", "m", "") + part % ("more", "part", ""),
                               "Invalid instance part, a module with instance itself")):
            with self.subTest(message=message):
                with self.assertRaises(moddesc.ModdescError) as cm:
                    describe('module m {\n doc "M."\n}\n' + text)
                self.assertIn(message, str(cm.exception))

    def test_any_stage(self):
        """The property of an argument for a schedule with dir=in, of version 2, false without it."""
        text = 'module m {\n doc "M."\n arg s kind=%s {\n doc "S."\n }\n}'
        for prop, expected in (("", False), (" any_stage=#false", False), (" any_stage=#true", True)):
            with self.subTest(prop=prop):
                source = moddesc.generate_source("m.nfmod", describe(text % ("scheduler dir=in" + prop)), "m_md.h")
                self.assertEqual(".subtype = SC_DIR_IN, .any_stage = true }" in source, expected)
                self.assertEqual(".subtype = SC_DIR_IN }" in source, not expected)
        for header, arg, message in ((HEADER_1, "scheduler dir=in any_stage=#true", "Unknown property any_stage of arg"),
                                     (None, "scheduler dir=in any_stage=1", "Expected #true or #false for any_stage"),
                                     (None, "scheduler dir=out any_stage=#true", "Invalid any_stage for dir=out"),
                                     (None, "string any_stage=#true", "Unknown property any_stage of arg")):
            with self.subTest(arg=arg, header=header):
                with self.assertRaises(moddesc.ModdescError) as cm:
                    if header:
                        moddesc.parse_description("t.nfmod", header + text % arg, UNITS)
                    else:
                        describe(text % arg)
                self.assertIn(message, str(cm.exception))

    def test_heartbeat(self):
        """The type heartbeat, as arming: of links and outputs of version 2 only, without properties of a value."""
        out = "output o type=heartbeat {\n doc \"O.\"\n }\n"
        link = "arg a kind=link type=heartbeat {\n doc \"A.\"\n }\n"
        text = 'module m {\n doc "M."\n' + link + out + "}"
        (module,) = describe(text)
        self.assertEqual(module.args[0].sig, ("a", "normal", "link", "heartbeat"))
        self.assertEqual(module.outputs[0].sig, ("o", "heartbeat"))
        source = moddesc.generate_source("m.nfmod", [module], "m_md.h")
        self.assertIn(".type = MD_ARG_TYPE_LINK, .subtype = LK_TYPE_HEARTBEAT }", source)
        self.assertIn('{ .name = "o", .type = LK_TYPE_HEARTBEAT }', source)
        with self.assertRaises(moddesc.ModdescError) as cm:
            moddesc.parse_description("t.nfmod", HEADER_1 + text, UNITS)
        self.assertIn("Invalid type heartbeat, expected one of float, bool, int", str(cm.exception))
        for body, message in {
            'arg a kind=const type=heartbeat {\n doc "A."\n}': "Invalid type heartbeat, expected one of float, bool, int",
            'arg a kind=link type=heartbeat quantity="1" {\n doc "A."\n}': "Invalid quantity for heartbeat",
            'arg a kind=link type=heartbeat min=0 {\n doc "A."\n}': "Invalid min for heartbeat",
            "output o type=heartbeat size=4 {\n doc \"O.\"\n}\n": "Invalid size for heartbeat",
            'output o type=heartbeat unit="Hz" {\n doc "O."\n}\n': "Invalid unit for heartbeat",
        }.items():
            with self.subTest(body=body):
                with self.assertRaises(moddesc.ModdescError) as cm:
                    describe('module m {\n doc "M."\n' + body + "\n}")
                self.assertIn(message, str(cm.exception))

    def test_version_2_rejected(self):
        cases = {
            "class risky": "Invalid class risky of module m, expected one of dangerous",
            "class": "Expected one string, the class, after class",
            "class dangerous\nclass dangerous": "Duplicate class",
            "class dangerous x=1": "Expected only a string in class",
            'warning "W."\nclass dangerous': "Invalid order in module m, expected doc, class, warning, symbol, arg, output",
            'warning " "': "Empty warning",
            "warning": "Expected one string, the text, after warning",
            'warning "W." {\n doc "D."\n}': "Expected only a string in warning",
            'warning "a\\nb"': "expected one line",
            'arg a kind=const type=arming {\n doc "A."\n}': "Invalid type arming, expected one of float, bool, int",
            'arg a kind=link type=arming quantity="1" {\n doc "A."\n}': "Invalid quantity for arming",
            'arg a kind=link type=arming min=0 {\n doc "A."\n}': "Invalid min for arming",
        }
        for body, message in cases.items():
            with self.subTest(body=body):
                with self.assertRaises(moddesc.ModdescError) as cm:
                    describe('module m {\n doc "M."\n' + body + "\n}")
                self.assertIn(message, str(cm.exception))

    def test_size(self):
        """A float vector on a link and on an output, and the C type that the firmware compares."""
        arg = 'arg c kind=link type=float quantity="time" {} {{\n doc "C."\n}}\n'
        out = 'output o type=float quantity="time" {} {{\n doc "O."\n}}\n'
        module = 'module m {{\n doc "M."\n{}}}'
        for size in (2, 16):
            with self.subTest(size=size):
                (m,) = describe(module.format(arg.format(f"size={size} optional=#true") + out.format(f"size={size}")))
                self.assertEqual(m.args[0].sig, ("c", "optional", "link", f"float[{size}]"))
                self.assertEqual(m.outputs[0].sig, ("o", f"float[{size}]"))
                source = moddesc.generate_source("m.nfmod", [m], "m_md.h")
                self.assertIn(f".type = MD_ARG_TYPE_LINK, .subtype = LK_TYPE_FLOAT_VECTOR({size}) }}", source)
                self.assertIn(f'{{ .name = "o", .type = LK_TYPE_FLOAT_VECTOR({size}) }}', source)
        cases = {
            arg.format("size=1"): "Invalid size 1, expected 2 to 16",
            out.format("size=17"): "Invalid size 17, expected 2 to 16",
            out.format("size=4.0"): "Expected integer for size",
            out.format("size=#true"): "Expected integer for size",
            arg.format('size="4"'): "Expected integer for size",
            arg.format("size=4 downsample=#true"): "Invalid downsample beside size",
            arg.format("size=4 min=0"): "Invalid min for float[4]",
            out.format("size=4 max=1.0"): "Invalid max for float[4]",
            'arg a kind=link type=int quantity="1" size=4 {\n doc "A."\n}\n': "Invalid size for int",
            "output o type=arming size=4 {\n doc \"O.\"\n}\n": "Invalid size for arming",
            'arg a kind=const type=float quantity="1" size=4 {\n doc "A."\n}\n': "Unknown property size",
            "arg a kind=scheduler dir=in size=4 {\n doc \"A.\"\n}\n": "Unknown property size",
        }
        for body, message in cases.items():
            with self.subTest(body=body):
                with self.assertRaises(moddesc.ModdescError) as cm:
                    describe(module.format(body))
                self.assertIn(message, str(cm.exception))
        with self.assertRaises(moddesc.ModdescError) as cm:
            moddesc.parse_description("t.nfmod", HEADER_1 + module.format(out.format("size=4")), UNITS)
        self.assertIn("Unknown property size", str(cm.exception))

    def test_unit(self):
        """A unit on a constant, a link, a vector and an output changes nothing in the generated code."""
        items = (
            'arg a kind=const type=float quantity="angle/time" {} default=1.0 {{\n doc "A."\n}}\n',
            'arg b kind=link type=float quantity="angle/time" {} min=0 {{\n doc "B."\n}}\n',
            'arg c kind=link type=float size=3 quantity="angle/time" {} {{\n doc "C."\n}}\n',
            'output o type=float quantity="angle/time" {} {{\n doc "O."\n}}\n',
        )
        module = 'module m {{\n doc "M."\n{}}}'

        def generated(unit):
            modules = describe(module.format("".join(item.format(unit) for item in items)))
            return moddesc.generate_header("m.nfmod", modules), moddesc.generate_source("m.nfmod", modules, "m_md.h")

        for unit in ("Hz", "rpm"):
            with self.subTest(unit=unit):
                self.assertEqual(generated(f'unit="{unit}"'), generated(""))
        cases = {
            items[0].format('unit="hz"'): "Invalid unit hz, expected one of Hz, rpm",
            items[1].format("unit=1"): "Expected string for unit",
            'arg a kind=const type=float quantity="1/time" unit="Hz" {\n doc "A."\n}\n':
                "Invalid unit for quantity 1/time, expected angle/time",
            'output o type=float quantity="x" unit="Hz" {\n doc "O."\n}\n': "Invalid unit for quantity x",
            'arg a kind=const type=int quantity="angle/time" unit="Hz" {\n doc "A."\n}\n': "Invalid unit for int",
            'arg a kind=link type=bool unit="Hz" {\n doc "A."\n}\n': "Invalid unit for bool",
            'output o type=arming unit="Hz" {\n doc "O."\n}\n': "Invalid unit for arming",
            'arg a kind=scheduler dir=in unit="Hz" {\n doc "A."\n}\n': "Unknown property unit",
        }
        for body, message in cases.items():
            with self.subTest(body=body):
                with self.assertRaises(moddesc.ModdescError) as cm:
                    describe(module.format(body))
                self.assertIn(message, str(cm.exception))
        with self.assertRaises(moddesc.ModdescError) as cm:
            text = HEADER_1 + module.format(items[3].format('unit="Hz"'))
            moddesc.parse_description("t.nfmod", text, UNITS)
        self.assertIn("Unknown property unit", str(cm.exception))

    def test_free_variable(self):
        """An output that is a variable alone declares it, for the outputs before and after it."""
        free = 'output o type=float quantity="x" {\n doc "O."\n }\n'
        rate = 'output v type=float quantity="x/time" {\n doc "V."\n }\n'
        for outputs in (free, free + rate, rate + free):
            with self.subTest(outputs=outputs):
                (module,) = describe('module m {\n doc "M."\n' + outputs + "}")
                self.assertEqual({o.sig[0]: o.node.props["quantity"] for o in module.outputs},
                                 {"o": "x", "v": "x/time"} if rate in outputs else {"o": "x"})

    def test_max_args(self):
        def module(count):
            args = "".join(f'arg a{i} kind=string {{\n doc "A."\n }}\n' for i in range(count))
            return 'module m {\n doc "M."\n' + args + "}"

        self.assertEqual(len(describe(module(16))[0].args), 16)
        with self.assertRaises(moddesc.ModdescError) as cm:
            describe(module(17))
        # At the line of the 17th arg: the header, the module and doc lines, three lines per arg before it
        self.assertEqual(str(cm.exception),
                         "[moddesc error]: t.nfmod:52: Too many args in module m, expected at most 16")

    def test_header(self):
        with self.assertRaises(moddesc.ModdescError) as cm:
            moddesc.parse_description("t.nfmod", ADD_F, UNITS)
        self.assertIn("Missing nodeflight-modules version=2 first", str(cm.exception))
        with self.assertRaises(moddesc.ModdescError) as cm:
            moddesc.parse_description("t.nfmod", "nodeflight-modules version=3\n" + ADD_F, UNITS)
        self.assertIn("Unsupported version 3, expected 1 or 2", str(cm.exception))
        # Errors of the KDL parser are errors of the description
        with self.assertRaises(moddesc.ModdescError) as cm:
            moddesc.parse_description("t.nfmod", HEADER + "/* c */\n", UNITS)
        self.assertIn("[moddesc error]: t.nfmod:2: Unsupported KDL: block comment", str(cm.exception))


class Generate(unittest.TestCase):
    def test_names(self):
        own = moddesc.CNames("sch_decim", "sch_decim")
        self.assertEqual((own.decl, own.init, own.arg_index("schedule_in")),
                         ("sch_decim_md_sch_decim", "sch_decim_init", "SCH_DECIM_ARG_SCHEDULE_IN"))
        other = moddesc.CNames("arithmetic", "add_f")
        self.assertEqual((other.decl, other.init, other.arg_index("a")),
                         ("arithmetic_md_add_f", "arithmetic_add_f_init", "ARITHMETIC_ADD_F_ARG_A"))

    def test_header(self):
        text = moddesc.generate_header("src/arithmetic.nfmod", describe(ADD_F))
        self.assertIn("extern const md_decl_t arithmetic_md_add_f;\n", text)
        self.assertIn("md_init_t arithmetic_add_f_init;\n"
                      "extern const uint32_t arithmetic_add_f_storage_size;\n", text)
        self.assertIn("#define ARITHMETIC_ADD_F_ARG_SCHEDULE 0\n"
                      "#define ARITHMETIC_ADD_F_ARG_A 1\n"
                      "#define ARITHMETIC_ADD_F_ARG_B 2\n", text)

    def test_source(self):
        text = moddesc.generate_source("src/arithmetic.nfmod", describe(ADD_F), "arithmetic_md.h")
        self.assertIn('#include "arithmetic_md.h"', text)
        self.assertIn('    { .name = "schedule", .mode = MD_ARG_MODE_NORMAL, .type = MD_ARG_TYPE_SCHEDULER, '
                      '.subtype = SC_DIR_IN },\n', text)
        self.assertIn('    { .name = "out", .type = LK_TYPE_FLOAT },\n    LK_NULL_TYPE\n', text)
        self.assertIn("    .args = arithmetic_md_add_f_args,\n"
                      "    .outputs = arithmetic_md_add_f_outputs,\n"
                      "    .init = arithmetic_add_f_init,\n"
                      "    .storage_size = &arithmetic_add_f_storage_size,\n"
                      "    .privileged = false\n", text)

    def test_subtypes(self):
        (module,) = describe("""
            module m {
                doc "M."
                arg p kind=peripheral type=any optional=#true {
                    doc "P."
                }
                arg g kind=peripheral type=gpio {
                    doc "G."
                }
                arg s kind=string {
                    doc "S."
                }
                arg b kind=const type=bool {
                    doc "B."
                }
            }
            """)
        text = moddesc.generate_source("m.nfmod", [module], "m_md.h")
        self.assertIn(".mode = MD_ARG_MODE_OPTIONAL, .type = MD_ARG_TYPE_PERIPHERAL, .subtype = PP_NONE }", text)
        self.assertIn(".type = MD_ARG_TYPE_PERIPHERAL, .subtype = PP_GPIO }", text)
        self.assertIn(".type = MD_ARG_TYPE_STRING, .subtype = 0 }", text)
        self.assertIn(".type = MD_ARG_TYPE_CONST, .subtype = LK_TYPE_BOOL }", text)
        # No outputs: NULL, as lk_register() and CAP expect
        self.assertIn("    .outputs = NULL,\n", text)

    def test_index(self):
        descriptions = [
            ("src/b/zeta.nfmod", describe(ADD_F.replace("add_f", "z_f")), "obj/src/b/zeta_md.h"),
            ("src/a/alpha.nfmod", describe(ADD_F) + describe(ADD_F.replace("add_f", "b_f")), "obj/src/a/alpha_md.h"),
        ]
        source, header = moddesc.generate_index(descriptions, "obj/moddesc/module_index.c")
        self.assertIn("extern const int module_index_count;\n", header)
        self.assertIn('#include "../src/a/alpha_md.h"\n#include "../src/b/zeta_md.h"\n', source)
        self.assertIn("    &alpha_md_add_f,\n    &alpha_md_b_f,\n    &zeta_md_z_f,\n};", source)

    def test_index_rejected(self):
        cases = {
            "Duplicate module add_f, also src/a.nfmod": [
                ("src/a.nfmod", describe(ADD_F), "a_md.h"), ("src/b.nfmod", describe(ADD_F), "b_md.h")],
            "Duplicate file name, also src/x/a.nfmod": [
                ("src/x/a.nfmod", describe(ADD_F), "a_md.h"),
                ("src/y/a.nfmod", describe(ADD_F.replace("add_f", "b_f")), "b_md.h")],
            "Invalid file name a-b": [("src/a-b.nfmod", describe(ADD_F), "a_md.h")],
            "Missing module descriptions": [],
        }
        for message, descriptions in cases.items():
            with self.subTest(message=message):
                with self.assertRaises(moddesc.ModdescError) as cm:
                    moddesc.generate_index(descriptions, "module_index.c")
                self.assertIn(message, str(cm.exception))


SYM_HEADER = "nodeflight-symbols version=1\n"

MUL_F = ADD_F.replace("add_f", "mul_f").replace('    doc "Adds."\n',
                                                '    doc "M."\n    symbol product\n    symbol gain when=param\n')

PRODUCT = """
symbol product width=40 height=40 {
    circle 0 0 radius=20
    line -6 -6 6 6
    port b side=bottom
}
"""

GAIN = """
symbol gain width=80 height=40 {
    polygon -40 -20 -40 20 40 0
    origin -12 0
    param-name 0 0
}
"""


def describe_symbols(text: str) -> dict:
    return moddesc.parse_symbols("t.nfsym", SYM_HEADER + textwrap.dedent(text))


class Symbols(unittest.TestCase):
    def test_module(self):
        (module,) = describe(MUL_F)
        self.assertEqual([(u.name, u.when) for u in module.symbols], [("product", None), ("gain", "param")])
        self.assertEqual(describe(ADD_F)[0].symbols, [])

    def test_module_rejected(self):
        cases = {
            "symbol a\nsymbol b": "Duplicate symbol without when",
            "symbol a\nsymbol b when=param\nsymbol c when=param": "Duplicate symbol when=param",
            "symbol a when=param": "Missing symbol without when in module m",
            "symbol a when=never": "Invalid when never, expected one of param",
            "symbol a scale=2": "Unknown property scale of symbol",
            "symbol": "Expected one string, the name, after symbol",
        }
        for text, message in cases.items():
            with self.subTest(text=text):
                with self.assertRaises(moddesc.ModdescError) as cm:
                    describe(f'module m {{\n doc "M."\n{text}\n}}\n')
                self.assertIn(message, str(cm.exception))
        with self.assertRaises(moddesc.ModdescError) as cm:
            describe('module m {\n symbol a\n doc "M."\n}\n')
        self.assertIn("Invalid order in module m", str(cm.exception))

    def test_valid(self):
        symbols = describe_symbols(PRODUCT + GAIN)
        self.assertEqual(list(symbols), ["product", "gain"])
        self.assertEqual((list(symbols["product"].ports), symbols["product"].has_param_name), (["b"], False))
        self.assertTrue(symbols["gain"].has_param_name)
        describe_symbols("""
            symbol all width=60 height=40 {
                rectangle -30 -20 30 20 radius=4
                curve 6 -11 3 -14 0 -12 -0.5 -7
                line 0 0 5 5 10 0
                polygon 0 0 10 0 2 2 0 10
                circle 0 0 radius=2.5
                text 0 -10 "num"
                port a text="+"
                port b text="−" side=bottom
            }
            """)

    def test_outline(self):
        describe_symbols("""
            // A concave back, and an end that is the start
            symbol concave width=60 height=40 stretch=#true {
                path -30 -20 {
                    line -8 -20
                    curve 8 -20 22 -12 30 0
                    curve 22 12 8 20 -8 20
                    line -30 20
                    curve -20 7 -20 -7 -30 -20
                }
            }
            // The other way around, and closed by the edge to the start
            symbol reverse width=60 height=40 {
                path -30 -20 {
                    line -20 0
                    line -30 20
                    line 30 20
                    line 30 -20
                }
            }
            symbol bubble width=60 height=40 {
                polygon -30 -20 20 0 -30 20
                bubble 25 radius=5
                origin -10 0
                line 0 0 5 0
                port in text="+"
            }
            // One edge on the lower side, a corner on the upper one, and a straight corner
            symbol up width=40 height=40 stretch=#true {
                polygon 0 -20 10 0 20 20 -20 20
            }
            symbol down width=40 height=40 {
                polygon -20 -20 20 -20 0 20
            }
            """)

    def test_curve(self):
        points = moddesc.curve_points((0, 0), (0.1, 0.2), (0.3, 0.7), (0.7, 0.9))
        self.assertEqual(len(points), 16)
        self.assertEqual(points[-1], (0.7, 0.9))
        # The middle: (p0 + 3 p1 + 3 p2 + p3) / 8
        self.assertAlmostEqual(points[7][0], 1.9 / 8)
        self.assertAlmostEqual(points[7][1], 3.6 / 8)

    def test_rejected(self):
        box = "rectangle -20 -20 20 20\n"
        cases = {
            "": "Missing outline of symbol s first",
            "line 0 0 1 1": "Missing outline of symbol s first",
            box + "arc 0 0": "Unknown node arc in symbol",
            "circle 0 0": "Missing property radius of circle",
            "circle 0 0 radius=0": "Invalid radius, expected number > 0",
            "circle 0 0 radius=21": "Invalid outline, expected to fill 40 x 40 around 0 0",
            "circle 1 0 radius=19": "expected to fill 40 x 40",
            "polygon -20 -20 -20 20 19 0": "expected to fill 40 x 40",
            "circle 0 radius=5": "Expected pairs of numbers in circle",
            "circle 0 0 1 1 radius=5": "Expected 1 point after circle",
            "rectangle 20 -20 -20 20": "expected the upper left corner first",
            "rectangle -20 -20 20 20 radius=21": "Invalid radius, more than half a side",
            "rectangle -20 -20 20 20 radius=-1": "Invalid radius, expected number >= 0",
            "polygon -20 -20 20 20": "Expected 3 to 64 points after polygon",
            "polygon -20 -20 0 0 20 -20 0 20": "expected two crossings at every height",
            # A star with five corners
            "polygon 0 -20 12 16 -19 -6 19 -6 -12 16": "expected two crossings at every height",
            # A bow tie, whose edges cross between the sides
            "polygon -20 -20 20 -20 -20 20 20 20": "expected two crossings at every height",
            # A horizontal edge between the sides
            "polygon -20 -20 20 -20 20 0 10 0 10 20 -20 20": "expected two crossings at every height",
            # An edge that runs back on the upper side
            "polygon -20 -20 20 -20 10 -20 20 20 -20 20": "expected two crossings at every height",
            # The back reaches past the centre
            "polygon -20 -20 20 0 -20 20 5 0": "expected two crossings at every height and centre inside",
            "polygon -20 -20 -20 -20 20 -20 20 20 -20 20": "Duplicate point in polygon",
            "path -20 -20": "Expected 2 to 64 nodes in path",
            "path -20 -20 {\n line 20 0\n}": "Expected 2 to 64 nodes in path",
            "path -20 -20 {\n" + " line 20 0\n" * 65 + "}": "Expected 2 to 64 nodes in path",
            "path -20 -20 0 0 {\n line 20 0\n line -20 20\n}": "Expected 1 point after path",
            "path -20 -20 {\n line 20 0 0 0\n line -20 20\n}": "Expected 1 point after line in path",
            "path -20 -20 {\n curve 20 0 0 0\n line -20 20\n}": "Expected 3 points after curve in path",
            "path -20 -20 {\n line 20 0\n text 0 0\n}": "Unknown node text in path",
            "path -20 -20 {\n line 20 0\n line 20 0\n line -20 20\n}": "Duplicate point in path",
            # Its control points reach the right side, the curve does not
            "path -20 -20 {\n line 0 -20\n curve 20 -20 20 20 0 20\n line -20 20\n}": "expected to fill 40 x 40",
            box + "path -20 -20 {\n line 20 0\n line -20 20\n}": "Invalid order in symbol s, expected a path as outline",
            box + "bubble 10": "Missing property radius of bubble",
            box + "bubble 10 0 radius=5": "Expected number x and number radius in bubble",
            box + "bubble 10 radius=0": "Invalid radius, expected number > 0",
            box + "bubble 16 radius=5": "expected to fill 40 x 40",
            box + "bubble 10 radius=5\nbubble 10 radius=5": "Invalid order in symbol s",
            box + "line 0 0 1 1\nbubble 10 radius=5": "Invalid order in symbol s",
            "bubble 0 radius=20": "Missing outline of symbol s first",
            "polygon -20 -20 9 0 -20 20\nbubble 15 radius=5": "Invalid bubble, expected no gap to the outline",
            box + "line 0 0": "Expected 2 to 64 points after line",
            box + "line" + " 1 1" * 65: "Expected 2 to 64 points after line",
            box + "line 0 0 1 1\n" * 64: "Too many nodes in symbol s, expected at most 64",
            box + "line 0 0 21 0": "Point 21 0 outside 40 x 40 with origin 0.0 0.0",
            box + "line 0 0 1e999 0": "Expected pairs of numbers in line",
            # Within the box to the right, not when the block faces left
            box + "origin 10 0\nline 0 0 -30 0": "Point -30 0 outside 40 x 40 with origin -10 0",
            box + "origin -10 0\nline 0 0 -10 0 20 0": "Point 20 0 outside 40 x 40 with origin 10 0",
            box + "line 0 0 21 0 turn=#true": "Point 21 0 outside 40 x 40 with origin 0.0 0.0",
            box + "line 0 0 1 1 turn=1": "Expected #true or #false for turn",
            box + 'text 0 0 "a" turn=#true': "Unknown property turn of text",
            box + "param-name 0 0 turn=#true": "Unknown property turn of param-name",
            box + "origin 0 0 turn=#true": "Unknown property turn of origin",
            "circle 0 0 radius=20 turn=#true": "Unknown property turn of circle",
            box + "origin 0": "Expected pairs of numbers in origin",
            box + "line 0 0 1 1\norigin 0 0": "Invalid order in symbol s, expected outline, origin, shapes, ports",
            box + "origin 0 0\norigin 0 0": "Invalid order in symbol s, expected outline, origin, shapes, ports",
            box + "circle 15 0 radius=6": "outside 40 x 40",
            box + "line 0 0 a 0": "Expected pairs of numbers in line",
            box + "line 0 0 1 1 radius=1": "Unknown property radius of line",
            box + "curve 0 0 1 1 2 2": "Expected 4 points after curve",
            box + "text 0 0": "Expected x, y and a text after text",
            box + 'text 0 0 " "': "Invalid text ' ', expected 1 to 16 characters",
            box + f'text 0 0 "{"a" * 17}"': "expected 1 to 16 characters",
            box + 'text 0 0 "a\\nb"': "expected 1 to 16 characters",
            box + "param-name 0 0\nparam-name 1 1": "Duplicate param-name",
            box + "port a": "Missing text or side of port a",
            box + 'port a text=""': "Invalid text '', expected 1 to 16 characters",
            box + "port a side=under": "Invalid side under, expected one of left, top, right, bottom",
            box + "port a side=top\nport a side=left": "Duplicate port a",
            box + "port a side=top\nline 0 0 1 1": "Invalid order in symbol s",
        }
        for text, message in cases.items():
            with self.subTest(text=text):
                with self.assertRaises(moddesc.ModdescError) as cm:
                    describe_symbols(f"symbol s width=40 height=40 {{\n{text}\n}}\n")
                self.assertIn(message, str(cm.exception))
        for text, message in {
            "symbol s width=50 height=40 {\n circle 0 0 radius=5\n}": "Invalid width 50, expected a multiple of 20",
            "symbol s width=220 height=40 {\n circle 0 0 radius=5\n}": "Invalid width 220, expected a multiple of 20, at most 200",
            # The drawing stays upright, so a turned block of 60 x 40 has room for 40 across
            "symbol s width=60 height=40 {\n rectangle -30 -20 30 20\n line 0 0 21 0\n}":
                "Point 21 0 outside 40 x 60 with origin 0.0 0.0",
            "symbol s width=40 {\n circle 0 0 radius=5\n}": "Missing property height of symbol",
            PRODUCT + PRODUCT: "Duplicate symbol product",
            PRODUCT.replace("height=40", "height=40 stretch=1"): "Expected #true or #false for stretch",
            PRODUCT.replace("height=40", "height=40 stretch=#true"): "Invalid stretch of symbol product",
            "shape s": "Unknown node shape, expected symbol",
            "": "Missing symbol",
        }.items():
            with self.subTest(text=text):
                with self.assertRaises(moddesc.ModdescError) as cm:
                    describe_symbols(text)
                self.assertIn(message, str(cm.exception))

    def test_turn(self):
        """A shape that turns with the block needs room in one direction only."""
        shapes = ("line 0 0 29 0 turn=%s", "circle 25 0 radius=4 turn=%s", "rectangle 21 -5 29 5 radius=1 turn=%s",
                  "polygon 21 0 29 0 25 5 turn=%s", "curve 0 0 29 0 29 1 29 2 turn=%s")
        for shape in shapes:
            text = f"symbol s width=60 height=40 {{\n rectangle -30 -20 30 20\n {shape}\n}}\n"
            with self.subTest(shape=shape):
                describe_symbols(text % "#true")
                with self.assertRaises(moddesc.ModdescError) as cm:
                    describe_symbols(text % "#false")
                self.assertIn("outside 40 x 60", str(cm.exception))

    def test_check(self):
        moddesc.check_symbols({"a/t.nfmod": describe(MUL_F)}, {"a/t.nfsym": describe_symbols(PRODUCT + GAIN)})
        moddesc.check_symbols({"a/t.nfmod": describe(ADD_F)}, {})
        extra = PRODUCT.replace("product", "extra")
        cases = {
            "[moddesc error]: a/t.nfmod:5: Unknown symbol product, expected in a/t.nfsym": {},
            "Unknown symbol gain, expected in a/t.nfsym": {"a/t.nfsym": describe_symbols(PRODUCT)},
            "a/u.nfsym:3: Unused symbol product": {
                "a/t.nfsym": describe_symbols(PRODUCT + GAIN), "a/u.nfsym": describe_symbols(PRODUCT)},
            "a/t.nfsym:15: Unused symbol extra": {"a/t.nfsym": describe_symbols(PRODUCT + GAIN + extra)},
            "a/t.nfsym:6: Unknown port schedule, no link argument of module mul_f": {
                "a/t.nfsym": describe_symbols(PRODUCT.replace("port b", "port schedule") + GAIN)},
            "a/t.nfmod:5: Invalid symbol product without when=param, it has param-name": {
                "a/t.nfsym": describe_symbols(PRODUCT.replace("line -6 -6 6 6", "param-name 0 0") + GAIN)},
        }
        for message, files in cases.items():
            with self.subTest(message=message):
                with self.assertRaises(moddesc.ModdescError) as cm:
                    moddesc.check_symbols({"a/t.nfmod": describe(MUL_F)}, files)
                self.assertIn(message, str(cm.exception))


class Install(unittest.TestCase):
    def test_duplicate(self):
        with self.assertRaises(moddesc.ModdescError) as cm:
            moddesc.install("unused", ["src/core/units.nfunits", "src/a/units.nfunits"])
        self.assertIn("[moddesc error]: src/a/units.nfunits: Duplicate file name units.nfunits, also src/core/units.nfunits",
                      str(cm.exception))


class PeripheralUse(unittest.TestCase):
    RATE = 'arg f kind=const type=int quantity="1" {\n doc "F."\n}\n'

    def module(self, props: str, more: str = "") -> str:
        return f'module m {{\n doc "M."\n arg p kind=peripheral {props} {{\n doc "P."\n }}\n{more}}}\n'

    def test_valid(self):
        for props in ("type=pwm rate=50", "type=pwm rate=12.5 mode=capture", "type=pwm rate=f",
                      "type=pwm rate=f factor=1000 mode=capture", "type=gpio edge=#true", "type=gpio edge=#false"):
            with self.subTest(props=props):
                (module,) = describe(self.module(props, self.RATE))
                self.assertEqual(module.args[0].sig[2], "peripheral")
                # For the tools only
                (plain,) = describe(self.module(props.split()[0], self.RATE))
                self.assertEqual(moddesc.generate_header("m.nfmod", [module]), moddesc.generate_header("m.nfmod", [plain]))
                self.assertEqual(moddesc.generate_source("m.nfmod", [module], "m_md.h"),
                                 moddesc.generate_source("m.nfmod", [plain], "m_md.h"))

    def test_rejected(self):
        cases = {
            "type=gpio rate=50": "Invalid rate for type=gpio",
            "type=any mode=capture": "Invalid mode for type=any",
            "type=pwm edge=#true": "Invalid edge for type=pwm",
            "type=pwm rate=0": "Invalid rate 0, expected more than 0",
            "type=pwm rate=#true": "Expected number for rate",
            "type=pwm rate=g": "Invalid rate g, expected number or const argument of type int",
            "type=pwm rate=p": "Invalid rate p, expected number or const argument of type int",
            "type=pwm rate=50 factor=1000": "Invalid factor, only beside a rate that names an argument",
            "type=pwm factor=1000": "Invalid factor, only beside a rate that names an argument",
            "type=pwm rate=f factor=0": "Invalid factor 0, expected more than 0",
            "type=pwm rate=f mode=burst": "Invalid mode burst, expected one of capture",
            "type=gpio edge=1": "Expected #true or #false for edge",
        }
        for props, message in cases.items():
            with self.subTest(props=props):
                with self.assertRaises(moddesc.ModdescError) as cm:
                    describe(self.module(props, self.RATE))
                self.assertIn(message, str(cm.exception))
        for rate in (self.RATE.replace("type=int", "type=float"), self.RATE.replace("const", "const optional=#true")):
            with self.subTest(rate=rate):
                with self.assertRaises(moddesc.ModdescError) as cm:
                    describe(self.module("type=pwm rate=f", rate))
                self.assertIn("Invalid rate f, expected number or const argument", str(cm.exception))

    def test_version_1(self):
        with self.assertRaises(moddesc.ModdescError) as cm:
            moddesc.parse_description("t.nfmod", "nodeflight-modules version=1\n" + self.module("type=pwm rate=50"), UNITS)
        self.assertIn("Unknown property rate of arg", str(cm.exception))


class Peripherals(unittest.TestCase):
    def test_valid(self):
        (pp,) = describe_pp(UART)
        self.assertEqual((pp.name, pp.type), ("uart", "serial"))
        self.assertEqual([a.sig for a in pp.args], [("pin_tx", "pin"), ("dma_tx", "dma")])
        # No args: a peripheral type without resources
        (pp,) = describe_pp('peripheral usb_vcp type=serial {\n doc "USB."\n}\n')
        self.assertEqual(pp.args, [])
        self.assertEqual(pp.units, moddesc.Unnumbered())
        # Numbered units: the second storage argument, from 0
        (pp,) = describe_pp('peripheral u type=serial {\n doc "U."\n unit storage=2 first=0\n'
                            ' arg pin kind=pin {\n doc "P."\n }\n}\n')
        self.assertEqual(pp.units, moddesc.Numbered(2, 0, 4))
        self.assertEqual([a.sig for a in pp.args], [("pin", "pin")])

    def test_shared(self):
        for text in ('type=pwm {\n doc "P."\n unit storage=1 first=1 shared=#true\n}',
                     'type=serial {\n doc "P."\n unit storage=1 first=1 shared=#false\n}',
                     'type=gpio {\n doc "P."\n edge shared=member\n}',
                     'type=gpio {\n doc "P."\n unit storage=1 first=1\n edge max=8\n}'):
            with self.subTest(text=text):
                describe_pp(f"peripheral p {text}\n")
        cases = {
            'type=serial {\n doc "P."\n unit storage=1 first=1 shared=#true\n}': "Invalid shared for type=serial",
            'type=pwm {\n doc "P."\n unit storage=1 first=1 shared=1\n}': "Expected #true or #false for shared",
            'type=pwm {\n doc "P."\n edge max=8\n}': "Invalid edge for type=pwm",
            'type=gpio {\n doc "P."\n edge\n}': "Expected only property shared or max in edge",
            'type=gpio {\n doc "P."\n edge max=8 shared=member\n}': "Expected only property shared or max in edge",
            'type=gpio {\n doc "P."\n edge min=8\n}': "Unknown property min of edge",
            'type=gpio {\n doc "P."\n edge max=0\n}': "Invalid max 0, expected integer >= 1",
            'type=gpio {\n doc "P."\n edge shared=unit\n}': "Invalid shared unit, expected one of member",
            'type=gpio {\n doc "P."\n edge max=8\n edge max=8\n}': "Invalid order in peripheral p",
            'type=gpio {\n doc "P."\n edge max=8\n unit storage=1 first=1\n}': "Invalid order in peripheral p",
        }
        for text, message in cases.items():
            with self.subTest(text=text):
                with self.assertRaises(moddesc.ModdescError) as cm:
                    describe_pp(f"peripheral p {text}\n")
                self.assertIn(message, str(cm.exception))

    def test_rejected(self):
        arg = 'arg pin kind=pin {\n doc "P."\n}\n'
        cases = {
            'peripheral p {\n doc "P."\n}': "Missing property type of peripheral",
            'peripheral p type=any {\n doc "P."\n}': "Invalid type any, expected one of gpio, serial, pwm, spi",
            'peripheral p type=gpio other=1 {\n doc "P."\n}': "Unknown property other of peripheral",
            'peripheral p type=gpio {\n' + arg + '}': "Expected one doc in peripheral p",
            'peripheral p type=gpio {\n' + arg + ' doc "P."\n}': "Invalid order in peripheral p",
            'peripheral p type=gpio {\n doc "P."\n arg pin {\n doc "P."\n }\n}': "Missing property kind of arg",
            'peripheral p type=gpio {\n doc "P."\n arg pin kind=tim {\n doc "P."\n }\n}':
                "Invalid kind tim, expected one of pin, dma",
            'peripheral p type=gpio {\n doc "P."\n arg pin kind=pin optional=#true {\n doc "P."\n }\n}':
                "Unknown property optional of arg",
            'peripheral p type=gpio {\n doc "P."\n arg pin kind=pin\n}': "Expected one doc in arg pin",
            'peripheral p type=gpio {\n doc "P."\n' + arg + arg + '}': "Duplicate arg pin",
            'peripheral p type=gpio {\n doc "P."\n output o\n}': "Unknown node output in peripheral",
            'peripheral p type=gpio {\n doc "P."\n' + arg + ' unit storage=1 first=1\n}': "Invalid order in peripheral p",
            'peripheral p type=gpio {\n doc "P."\n unit storage=1 first=1\n unit storage=1 first=1\n}':
                "Invalid order in peripheral p",
            'peripheral p type=gpio {\n doc "P."\n unit storage=0 first=1\n}': "Invalid storage 0, expected integer >= 1",
            'peripheral p type=gpio {\n doc "P."\n unit storage=1 first=-1\n}': "Invalid first -1, expected integer >= 0",
            'peripheral p type=gpio {\n doc "P."\n unit storage=1\n}': "Missing property first of unit",
            'peripheral p type=gpio {\n doc "P."\n unit 1 storage=1 first=1\n}':
                "Expected only properties storage, first and shared in unit",
            UART + UART: "Duplicate peripheral uart",
            'module m {\n doc "M."\n}': "Unknown node module, expected peripheral",
            "": "Missing peripheral",
        }
        for text, message in cases.items():
            with self.subTest(text=text):
                with self.assertRaises(moddesc.ModdescError) as cm:
                    describe_pp(text)
                self.assertIn(message, str(cm.exception))

    def test_header(self):
        # A module description is not a peripheral type description, nor the reverse
        with self.assertRaises(moddesc.ModdescError) as cm:
            moddesc.parse_peripherals("t.nfperiph", HEADER + ADD_F)
        self.assertIn("[moddesc error]: t.nfperiph:1: Missing nodeflight-peripherals version=1 first", str(cm.exception))
        with self.assertRaises(moddesc.ModdescError) as cm:
            moddesc.parse_description("t.nfmod", PP_HEADER + UART, UNITS)
        self.assertIn("Missing nodeflight-modules version=2 first", str(cm.exception))
        with self.assertRaises(moddesc.ModdescError) as cm:
            moddesc.parse_peripherals("t.nfperiph", "nodeflight-peripherals version=2\n" + UART)
        self.assertIn("Unsupported version 2", str(cm.exception))

    def test_names(self):
        own = moddesc.CNames("uart", "uart")
        self.assertEqual((own.decl, own.init, own.storage, own.arg_index("pin_tx")),
                         ("uart_md_uart", "uart_init", "uart_if_t", "UART_ARG_PIN_TX"))
        other = moddesc.CNames("timers", "pwm_out")
        self.assertEqual((other.decl, other.init, other.storage, other.arg_index("pin")),
                         ("timers_md_pwm_out", "timers_pwm_out_init", "timers_pwm_out_if_t",
                          "TIMERS_PWM_OUT_ARG_PIN"))

    def test_header_file(self):
        text = moddesc.generate_pp_header("src/p/uart.nfperiph", describe_pp(UART))
        self.assertIn('#include "core/peripheral.h"\n', text)
        self.assertIn("extern const pp_decl_t uart_md_uart;\n", text)
        self.assertIn("pp_init_t uart_init;\n", text)
        self.assertIn("#define UART_ARG_PIN_TX 0\n#define UART_ARG_DMA_TX 1\n", text)
        self.assertIn("docs/peripheral_descriptions.md", text)

    def test_source(self):
        text = moddesc.generate_pp_source("src/p/uart.nfperiph", describe_pp(UART), "uart_md.h", "p/uart.h")
        self.assertIn('#include "uart_md.h"\n', text)
        self.assertIn('#include "p/uart.h"\n', text)
        self.assertIn("const pp_decl_t uart_md_uart = {\n"
                      '    .name = "uart",\n'
                      "    .type = PP_SERIAL,\n"
                      "    .num_rscs = 2,\n"
                      "    .init = uart_init,\n"
                      "    .storage_size = sizeof(uart_if_t)\n"
                      "};\n", text)
        (pp,) = describe_pp('peripheral host_stdio type=serial {\n doc "S."\n}\n')
        text = moddesc.generate_pp_source("src/host_stdio.nfperiph", [pp], "host_stdio_md.h", "host_stdio.h")
        self.assertIn("    .num_rscs = 0,\n", text)

    def test_include_name(self):
        self.assertEqual(moddesc.include_name("src/target/stm32f/peripheral/uart.nfperiph", ["lib", "src"], "uart.h"),
                         "target/stm32f/peripheral/uart.h")
        self.assertEqual(moddesc.include_name("src/uart.nfperiph", ["src"], "uart.h"), "uart.h")
        with self.assertRaises(moddesc.ModdescError) as cm:
            moddesc.include_name("other/uart.nfperiph", ["src"], "uart.h")
        self.assertIn("Missing include directory of other/uart.nfperiph, expected one of src", str(cm.exception))


if __name__ == "__main__":
    unittest.main()
