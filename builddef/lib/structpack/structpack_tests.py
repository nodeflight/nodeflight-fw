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
Tests for structpack.py

Run with:
    python3 builddef/lib/structpack/structpack_tests.py

Tests of the generated C code compile and run small programs, with
sanitizers when available. They use $CC, clang or cc, whichever is found
first, and are skipped if no compiler is found.
"""

import doctest
import io
import os
import shutil
import subprocess
import sys
import tempfile
import textwrap
import unittest

import structpack

SCRIPT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "structpack.py")


def parse(toml: str) -> structpack.StructFileDef:
    return structpack.StructFileDef(io.BytesIO(textwrap.dedent(toml).encode()))


def struct(fields: str, extra: str = "") -> structpack.StructDef:
    return parse(
        f"""
        [struct.s]
        name = "s"
        {extra}
        field = [{fields}]
        """
    ).structs[0]


def generate(toml: str) -> str:
    return "\n".join(structpack.gen_cheader(parse(toml)))


def load_tests(loader, tests, ignore):
    tests.addTests(doctest.DocTestSuite(structpack))
    return tests


class TestLayout(unittest.TestCase):
    def test_bits_are_msb_first(self):
        st = struct(
            '{ name = "a", bits = 4, type = "uint" },'
            '{ name = "b", bits = 8, type = "uint" },'
        )
        a, b = st.fields
        self.assertEqual([(p.byte_idx, p.mask) for p in a.parts], [(0, 0xF0)])
        self.assertEqual(
            [(p.byte_idx, p.mask) for p in b.parts], [(0, 0x0F), (1, 0xF0)]
        )
        self.assertEqual(st.length, 2)

    def test_bytes_field_aligns_to_byte(self):
        st = struct(
            '{ name = "a", bits = 3, type = "uint" },'
            '{ name = "b", bytes = 1, type = "uint" },'
        )
        self.assertEqual(st.fields[1].parts[0].byte_idx, 1)
        self.assertEqual(st.length, 2)

    def test_length_rounds_up(self):
        st = struct('{ name = "a", bits = 9, type = "uint" }')
        self.assertEqual(st.length, 2)

    def test_pad_variants(self):
        # Bit offset of the field after the pad, when the pad starts at bit 1
        cases = {
            "bits = 3": 4,
            "bytes = 2": 24,  # aligns to a byte first
            "align_bits = 4": 4,
            "align_bytes = 2": 16,
            "start_bits = 20": 20,
            "start_bytes = 5": 40,
        }
        for pad, expected in cases.items():
            with self.subTest(pad=pad):
                st = struct(
                    '{ name = "a", bits = 1, type = "uint" },'
                    f'{{ type = "pad", {pad} }},'
                    '{ name = "b", bits = 1, type = "uint" },'
                )
                b = st.fields[1].parts[0]
                offset = b.byte_idx * 8 + (7 - b.start_bit)
                self.assertEqual(offset, expected)


class TestValidation(unittest.TestCase):
    def assertInvalid(self, fields, message, extra=""):
        with self.assertRaises(ValueError) as cm:
            struct(fields, extra)
        self.assertIn(message, str(cm.exception))

    def test_pad_needs_exactly_one_key(self):
        self.assertInvalid('{ type = "pad" }', "exactly one of")
        self.assertInvalid('{ type = "pad", bits = 1, bytes = 1 }', "exactly one of")

    def test_pad_old_keys_rejected(self):
        self.assertInvalid('{ type = "pad", align = 8 }', "exactly one of")
        self.assertInvalid('{ type = "pad", start = 8 }', "exactly one of")

    def test_field_needs_exactly_one_size(self):
        self.assertInvalid('{ name = "a", type = "uint" }', "bits/bytes")
        self.assertInvalid('{ name = "a", bits = 8, bytes = 1, type = "uint" }', "bits/bytes")

    def test_unknown_type(self):
        self.assertInvalid('{ name = "a", bits = 8, type = "unit" }', "unknown type")

    def test_unknown_generate_option(self):
        self.assertInvalid(
            '{ name = "a", bits = 8, type = "uint" }', "struct s: unknown", 'generate = ["pakc"]'
        )
        with self.assertRaises(ValueError):
            parse('generate = ["pakc"]\n[struct.s]\nname = "s"\nfield = []')

    def test_field_generate_only_set_get(self):
        self.assertInvalid(
            '{ name = "a", bits = 8, type = "uint", generate = ["pack"] }',
            "struct s, field a: unknown generate option",
        )


class TestGenerate(unittest.TestCase):
    FIELDS = '[{ name = "a", bits = 8, type = "uint" }]'

    def test_struct_level_adds_and_removes(self):
        out = generate(
            f"""
            generate = ["struct", "pack"]
            [struct.x]
            name = "x"
            generate = ["-pack", "unpack"]
            field = {self.FIELDS}
            [struct.y]
            name = "y"
            field = {self.FIELDS}
            """
        )
        self.assertNotIn("x_pack(", out)
        self.assertIn("x_unpack(", out)
        self.assertIn("y_pack(", out)
        self.assertNotIn("y_unpack(", out)

    def test_field_level_set_get(self):
        out = generate(
            """
            [struct.x]
            name = "x"
            field = [
                { name = "a", bits = 8, type = "uint", generate = ["set"] },
                { name = "b", bits = 8, type = "uint" },
            ]
            """
        )
        self.assertIn("x_set_a (", out)
        self.assertNotIn("x_set_b (", out)
        self.assertNotIn("x_get_a (", out)

    def test_log_per_struct(self):
        out = generate(
            f"""
            generate = ["struct"]
            [struct.x]
            name = "x"
            generate = ["log"]
            field = {self.FIELDS}
            [struct.y]
            name = "y"
            field = {self.FIELDS}
            """
        )
        self.assertIn("x_log(", out)
        self.assertNotIn("y_log(", out)
        self.assertIn("#include <inttypes.h>", out)

    def test_no_inttypes_without_log(self):
        out = generate(f'[struct.x]\nname = "x"\nfield = {self.FIELDS}')
        self.assertNotIn("inttypes", out)


class TestCommandLine(unittest.TestCase):
    GOOD = '[struct.x]\nname = "x"\ngenerate = ["struct"]\nfield = [{ name = "a", bits = 8, type = "uint" }]\n'
    BAD = '[struct.x]\nname = "x"\nfield = [{ type = "pad" }]\n'

    def run_sp(self, toml, *args):
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "in.toml")
            with open(path, "w") as f:
                f.write(toml)
            res = subprocess.run(
                [sys.executable, SCRIPT, "-i", path, *args],
                capture_output=True,
                text=True,
                cwd=d,
            )
            return res, d

    def test_stdout_without_output(self):
        res, _ = self.run_sp(self.GOOD)
        self.assertEqual(res.returncode, 0)
        self.assertIn("typedef struct x_t", res.stdout)

    def test_error_without_output_shows_real_error(self):
        res, _ = self.run_sp(self.BAD)
        self.assertNotEqual(res.returncode, 0)
        self.assertIn("pad needs exactly one of", res.stderr)
        self.assertNotIn("AttributeError", res.stderr)

    def test_error_removes_stale_output(self):
        with tempfile.TemporaryDirectory() as d:
            src = os.path.join(d, "in.toml")
            out = os.path.join(d, "out.h")
            with open(src, "w") as f:
                f.write(self.BAD)
            with open(out, "w") as f:
                f.write("stale")
            res = subprocess.run(
                [sys.executable, SCRIPT, "-i", src, "-o", out], capture_output=True
            )
            self.assertNotEqual(res.returncode, 0)
            self.assertFalse(os.path.exists(out))


def find_cc():
    for cc in (os.environ.get("CC"), "clang", "cc"):
        if cc and shutil.which(cc):
            return cc
    return None


CC = find_cc()

TEST_LOG_H = """\
#pragma once
__attribute__((format(printf, 1, 2))) void test_log(const char *fmt, ...);
"""

MAIN_PRELUDE = """\
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "t.h"

void test_log(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vprintf(fmt, ap);
  va_end(ap);
  putchar('\\n');
}

static int fails = 0;
#define CHECK(c)                                                              \\
  do {                                                                        \\
    if (!(c)) {                                                               \\
      printf("FAIL line %d: %s\\n", __LINE__, #c);                             \\
      fails++;                                                                \\
    }                                                                         \\
  } while (0)
"""


@unittest.skipIf(CC is None, "no C compiler found")
class TestGeneratedC(unittest.TestCase):
    _sanitize = None

    @classmethod
    def sanitize_flags(cls, d):
        if cls._sanitize is None:
            probe = os.path.join(d, "probe.c")
            with open(probe, "w") as f:
                f.write("int main(void) { return 0; }\n")
            flags = ["-fsanitize=address,undefined"]
            res = subprocess.run(
                [CC, *flags, probe, "-o", os.path.join(d, "probe")],
                capture_output=True,
            )
            cls._sanitize = flags if res.returncode == 0 else []
        return cls._sanitize

    def run_c(self, toml: str, body: str) -> str:
        with tempfile.TemporaryDirectory() as d:
            with open(os.path.join(d, "t.toml"), "w") as f:
                f.write(textwrap.dedent(toml))
            with open(os.path.join(d, "test_log.h"), "w") as f:
                f.write(TEST_LOG_H)
            with open(os.path.join(d, "main.c"), "w") as f:
                f.write(MAIN_PRELUDE)
                f.write("int main(void) {\n")
                f.write(textwrap.dedent(body))
                f.write('  printf("fails=%d\\n", fails);\n  return fails;\n}\n')
            subprocess.run(
                [sys.executable, SCRIPT, "-i", "t.toml", "-o", "t.h"], cwd=d, check=True
            )
            cc = subprocess.run(
                [CC, "-std=c11", "-Wall", "-Wextra", "-Werror",
                 *self.sanitize_flags(d), "-I.", "main.c", "-o", "t"],
                cwd=d, capture_output=True, text=True,
            )
            self.assertEqual(cc.returncode, 0, cc.stderr)
            res = subprocess.run(["./t"], cwd=d, capture_output=True, text=True)
            self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
            self.assertEqual(res.stderr, "", "sanitizer output")
            return res.stdout

    UINT_TOML = """
        generate = ["struct", "pack", "unpack", "set", "get", "length"]
        [struct.u]
        name = "u"
        field = [
            { name = "ver", bits = 4, type = "uint" },
            { name = "cls", bits = 8, type = "uint" },
            { name = "flow", bits = 20, type = "uint" },
            { name = "len", bytes = 2, type = "uint" },
            { name = "big", bytes = 8, type = "uint" },
            { type = "pad", bits = 4 },
            { name = "tail", bits = 4, type = "uint" },
        ]
    """

    UINT_EXPECTED = """
        static const uint8_t exp[15] = {0x6a, 0xb1, 0x23, 0x45, 0xbe, 0xef,
                                        0x01, 0x02, 0x03, 0x04, 0x05, 0x06,
                                        0x07, 0x08, 0x09};
        u_t v = {.ver = 0x6, .cls = 0xab, .flow = 0x12345, .len = 0xbeef,
                 .big = 0x0102030405060708ull, .tail = 0x9};
        uint8_t buf[32];
        (void)v;
        (void)exp;
    """

    def test_uint_pack_unpack(self):
        self.run_c(self.UINT_TOML, self.UINT_EXPECTED + """
            CHECK(U_LEN == 15);
            memset(buf, 0xee, sizeof buf);
            CHECK(u_pack(buf, sizeof buf, &v) == 15);
            CHECK(memcmp(buf, exp, 15) == 0);

            u_t w;
            memset(&w, 0x55, sizeof w);
            CHECK(u_unpack(&w, exp, 15) == 15);
            CHECK(w.ver == v.ver && w.cls == v.cls && w.flow == v.flow);
            CHECK(w.len == v.len && w.big == v.big && w.tail == v.tail);
        """)

    def test_uint_out_of_range_is_masked(self):
        self.run_c(self.UINT_TOML, self.UINT_EXPECTED + """
            v.ver = 0xff;
            v.flow = 0xffffffff;
            u_pack(buf, sizeof buf, &v);
            CHECK(buf[0] == 0xfa);
            CHECK(buf[1] == 0xbf && buf[2] == 0xff && buf[3] == 0xff);
            CHECK(buf[4] == 0xbe);
        """)

    def test_uint_set_get(self):
        self.run_c(self.UINT_TOML, self.UINT_EXPECTED + """
            CHECK(u_get_flow(exp) == 0x12345);
            CHECK(u_get_big(exp) == 0x0102030405060708ull);

            memset(buf, 0, sizeof buf);
            u_set_flow(buf, 0xffffffff);
            static const uint8_t flow_only[15] = {0, 0x0f, 0xff, 0xff};
            CHECK(memcmp(buf, flow_only, 15) == 0);

            memcpy(buf, exp, 15);
            u_set_cls(buf, 0x00);
            CHECK(buf[0] == 0x60 && buf[1] == 0x01);
        """)

    def test_short_buffers(self):
        self.run_c(self.UINT_TOML, self.UINT_EXPECTED + """
            CHECK(u_pack(buf, 14, &v) == -1);
            CHECK(u_unpack(&v, exp, 14) == -1);
        """)

    STRING_TOML = """
        generate = ["struct", "pack", "unpack", "set", "get"]
        [struct.s]
        name = "s"
        field = [
            { name = "a", bits = 8, type = "uint" },
            { name = "name", bytes = 8, type = "string" },
            { name = "b", bits = 8, type = "uint" },
        ]
    """

    def test_string_zero_padded_no_leak(self):
        self.run_c(self.STRING_TOML, """
            s_t v;
            uint8_t buf[16];
            memset(&v, 0, sizeof v);
            v.a = 0xaa;
            v.b = 0xbb;
            strcpy(v.name, "hi");
            memcpy(v.name + 3, "LEAK", 4);
            memset(buf, 0xee, sizeof buf);
            CHECK(s_pack(buf, sizeof buf, &v) == 10);
            static const uint8_t exp[10] = {0xaa, 'h', 'i', 0, 0, 0, 0, 0, 0, 0xbb};
            CHECK(memcmp(buf, exp, 10) == 0);
        """)

    def test_string_full_length(self):
        self.run_c(self.STRING_TOML, """
            s_t v, w;
            uint8_t buf[16];
            memset(&v, 0, sizeof v);
            memcpy(v.name, "ABCDEFGH", 8);
            s_pack(buf, sizeof buf, &v);
            CHECK(memcmp(buf + 1, "ABCDEFGH", 8) == 0);
            memset(&w, 0x55, sizeof w);
            s_unpack(&w, buf, 10);
            CHECK(sizeof w.name == 9);
            CHECK(strcmp(w.name, "ABCDEFGH") == 0);
        """)

    def test_string_set_get(self):
        self.run_c(self.STRING_TOML, """
            uint8_t buf[10];
            memset(buf, 0xee, sizeof buf);
            s_set_name(buf, "yo");
            CHECK(memcmp(buf + 1, "yo\\0\\0\\0\\0\\0\\0", 8) == 0);
            CHECK(buf[0] == 0xee && buf[9] == 0xee);
            char name[9];
            memset(name, 0x55, sizeof name);
            s_get_name(name, buf);
            CHECK(strcmp(name, "yo") == 0);
        """)

    def test_log_formats(self):
        out = self.run_c("""
            generate = ["struct", "log"]
            logfunc = "test_log"
            includes = ["test_log.h"]
            [struct.l]
            name = "l"
            field = [
                { name = "a8", bits = 8, type = "uint" },
                { name = "a16", bits = 16, type = "uint" },
                { name = "a32", bits = 32, type = "uint" },
                { name = "a64", bits = 64, type = "uint" },
                { name = "s", bytes = 4, type = "string" },
                { name = "tail", bits = 8, type = "uint" },
            ]
        """, """
            l_t v = {0x12, 0x3456, 0x789abcde, 0x0123456789abcdefull, "abcd", 0x7f};
            l_log(&v);
        """)
        self.assertEqual(
            out.splitlines()[:6],
            [
                "a8         = 0x12",
                "a16        = 0x3456",
                "a32        = 0x789abcde",
                "a64        = 0x0123456789abcdef",
                "s          = abcd",
                "tail       = 0x7f",
            ],
        )


if __name__ == "__main__":
    unittest.main()
