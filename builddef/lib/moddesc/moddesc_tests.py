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
Tests for moddesc.py: the KDL subset, the validation of descriptions and the
comparison with declarations.

Run with:
    python3 builddef/lib/moddesc/moddesc_tests.py
"""

import textwrap
import unittest

import moddesc

HEADER = "nodeflight-modules version=1\n"

ADD_F = """
module add_f {
    doc "Adds."
    arg schedule kind=scheduler dir=in {
        doc "Schedule."
    }
    arg in_1 kind=link type=float quantity="x" {
        doc "First."
    }
    arg in_2 kind=link type=float quantity="x" {
        doc "Second."
    }
    output out type=float quantity="x" {
        doc "Sum."
    }
}
"""


def describe(text: str) -> list:
    return moddesc.parse_description("t.kdl", HEADER + textwrap.dedent(text))


class KdlSubset(unittest.TestCase):
    def test_values(self):
        nodes = moddesc.parse_kdl("t.kdl", 'n a "b\\"c" 1 -2.5 1e3 #true k=v; m {\n  c\n}\n')
        self.assertEqual(nodes[0].args, ["a", 'b"c', 1, -2.5, 1000.0, True])
        self.assertEqual(nodes[0].props, {"k": "v"})
        self.assertEqual(nodes[1].children[0].name, "c")

    def test_comments(self):
        nodes = moddesc.parse_kdl("t.kdl", "// top\nn 1 // tail\n")
        self.assertEqual([(n.name, n.args) for n in nodes], [("n", [1])])

    def test_rejected(self):
        cases = {
            "/* c */ n": "block comment",
            "/-n": "slashdash",
            "n (u8)1": "type annotation",
            'n #"raw"#': "raw string",
            'n """\nx\n"""': "multi-line string",
            "n #null": "keyword #null",
            "n 0x10": "number 0x10",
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
                with self.assertRaises(moddesc.ModdescError) as cm:
                    moddesc.parse_kdl("t.kdl", text)
                self.assertIn(message, str(cm.exception))


class Descriptions(unittest.TestCase):
    def test_valid(self):
        (module,) = describe(ADD_F)
        self.assertEqual(module.name, "add_f")
        self.assertEqual([a.sig for a in module.args], [
            ("schedule", "normal", "scheduler", "in"),
            ("in_1", "normal", "link", "float"),
            ("in_2", "normal", "link", "float"),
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
            'module m {\n doc "M."\n output o type=float quantity="x" {\n doc "O."\n }\n}':
                "Unbound quantity variable x",
            'module m {\n doc "M."\n arg a kind=scheduler type=in {\n doc "A."\n }\n}': "Unknown property type",
            'module m {\n doc "M."\n arg a kind=link type=int quantity="1" min=0.5 {\n doc "A."\n }\n}':
                "Expected integer for min",
            'module m {\n doc "M."\n arg a kind=link type=float quantity="1" default=1 {\n doc "A."\n }\n}':
                "Unknown property default",
            'module m {\n doc "M."\n arg a kind=const type=float quantity="1" max=1 default=2 {\n doc "A."\n }\n}':
                "outside min to max",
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

    def test_header(self):
        with self.assertRaises(moddesc.ModdescError) as cm:
            moddesc.parse_description("t.kdl", ADD_F)
        self.assertIn("Missing nodeflight-modules version=1 first", str(cm.exception))
        with self.assertRaises(moddesc.ModdescError) as cm:
            moddesc.parse_description("t.kdl", "nodeflight-modules version=2\n" + ADD_F)
        self.assertIn("Unsupported version 2", str(cm.exception))


class Compare(unittest.TestCase):
    HELPER = "\n".join([
        "module add_f",
        "arg schedule normal scheduler in",
        "arg in_1 normal link float",
        "arg in_2 normal link float",
        "output out float",
    ])

    def test_equal(self):
        decls = moddesc.parse_helper(self.HELPER, "helper")
        (module,) = describe(ADD_F)
        self.assertEqual(moddesc.compare(module, decls["add_f"]), [])

    def test_differences(self):
        decls = moddesc.parse_helper(self.HELPER.replace("in_2 normal link float", "in_2 optional link int")
                                     + "\noutput extra float", "helper")
        (module,) = describe(ADD_F)
        errors = moddesc.compare(module, decls["add_f"])
        self.assertEqual(errors, [
            "t.kdl:11: add_f arg 3 in_2: mode normal, MD_DECL optional",
            "t.kdl:11: add_f arg 3 in_2: type float, MD_DECL int",
            "t.kdl:3: add_f: output count 1, MD_DECL 2",
        ])

    def test_helper_lines(self):
        with self.assertRaises(moddesc.ModdescError):
            moddesc.parse_helper("arg x normal link float", "helper")


if __name__ == "__main__":
    unittest.main()
