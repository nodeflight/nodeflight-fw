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

    def test_tail_starts_at_byte_and_is_not_counted(self):
        st = struct(
            '{ name = "a", bits = 3, type = "uint" },'
            '{ name = "t", type = "str" },'
        )
        self.assertEqual(st.length, 1)
        self.assertEqual([t.name for t in st.tail], ["t"])

    def test_no_tail(self):
        self.assertEqual(struct('{ name = "a", bits = 8, type = "uint" }').tail, [])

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

    def test_tail_must_be_last(self):
        self.assertInvalid(
            '{ name = "t", type = "str" }, { name = "a", bits = 8, type = "uint" }',
            "struct s, field a: after tail field t",
        )
        self.assertInvalid('{ name = "t", type = "data" }, { type = "pad", bits = 8 }', "after tail field t")
        self.assertInvalid('{ name = "t", type = "str" }, { name = "u", type = "str" }', "after tail field t")

    def test_tail_takes_no_size(self):
        self.assertInvalid('{ name = "t", bytes = 4, type = "str" }', "field t: tail takes no bits/bytes")

    def test_float_needs_32_bits(self):
        self.assertInvalid('{ name = "f", bytes = 8, type = "float" }', "field f: float needs 32 bits")
        self.assertInvalid('{ name = "f", bits = 16, type = "float" }', "float needs 32 bits")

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
        self.assertNotIn("string.h", out)

    def test_bytes_one_memcpy(self):
        out = generate(
            """
            generate = ["pack", "unpack"]
            [struct.x]
            name = "x"
            field = [{ name = "a", bits = 8, type = "uint" }, { name = "id", bytes = 20, type = "bytes" }]
            """
        )
        self.assertIn("#include <string.h>", out)
        self.assertIn("memcpy(&dst[1], src->id, 20);", out)
        self.assertIn("memcpy(dst->id, &src[1], 20);", out)
        self.assertNotIn("dst[2] =", out)

    def test_tail_has_no_set_get(self):
        out = generate(
            """
            generate = ["struct", "set", "get"]
            [struct.x]
            name = "x"
            field = [{ name = "a", bits = 8, type = "uint" }, { name = "t", type = "str" }]
            """
        )
        self.assertIn("x_set_a (", out)
        self.assertNotIn("x_set_t", out)
        self.assertNotIn("x_get_t", out)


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

    def generate(self, d, toml, out):
        src = os.path.join(d, "in.toml")
        with open(src, "w") as f:
            f.write(toml)
        res = subprocess.run([sys.executable, SCRIPT, "-i", src, "-o", out], capture_output=True)
        self.assertEqual(res.returncode, 0)

    def test_unchanged_output_is_not_written(self):
        with tempfile.TemporaryDirectory() as d:
            out = os.path.join(d, "out.h")
            self.generate(d, self.GOOD, out)
            os.utime(out, (1, 1))
            # A comment changes the TOML file, not the header
            self.generate(d, "# comment\n" + self.GOOD, out)
            self.assertEqual(os.stat(out).st_mtime, 1)

    def test_changed_output_is_written(self):
        with tempfile.TemporaryDirectory() as d:
            out = os.path.join(d, "out.h")
            self.generate(d, self.GOOD, out)
            os.utime(out, (1, 1))
            self.generate(d, self.GOOD.replace('name = "a"', 'name = "b"'), out)
            self.assertNotEqual(os.stat(out).st_mtime, 1)

    def test_stamp_is_created_once(self):
        with tempfile.TemporaryDirectory() as d:
            stamp = os.path.join(d, "sub", "headers.stamp")
            for _ in range(2):
                res = subprocess.run([sys.executable, SCRIPT, "--stamp", stamp], capture_output=True)
                self.assertEqual(res.returncode, 0)
                if _ == 0:
                    os.utime(stamp, (1, 1))
            self.assertEqual(os.stat(stamp).st_mtime, 1)
            self.assertEqual(os.stat(stamp).st_size, 0)

    def test_input_is_required_without_stamp(self):
        res = subprocess.run([sys.executable, SCRIPT], capture_output=True, text=True)
        self.assertNotEqual(res.returncode, 0)
        self.assertIn("--input", res.stderr)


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

    INT_TOML = """
        generate = ["struct", "pack", "unpack", "set", "get", "length"]
        [struct.i]
        name = "i"
        field = [
            { name = "n4", bits = 4, type = "int" },
            { name = "n12", bits = 12, type = "int" },
            { name = "n32", bytes = 4, type = "int" },
            { name = "n64", bytes = 8, type = "int" },
            { name = "f", bytes = 4, type = "float" },
        ]
    """

    def test_int_float_pack_unpack(self):
        self.run_c(self.INT_TOML, """
            i_t v = {.n4 = -8, .n12 = -2, .n32 = -7, .n64 = -2, .f = 1.5f};
            static const uint8_t exp[18] = {0x8f, 0xfe, 0xff, 0xff, 0xff, 0xf9,
                                            0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xfe,
                                            0x3f, 0xc0, 0x00, 0x00};
            uint8_t buf[18];
            i_t w;
            CHECK(I_LEN == 18);
            CHECK(i_pack(buf, sizeof buf, &v) == 18);
            CHECK(memcmp(buf, exp, 18) == 0);
            memset(&w, 0x55, sizeof w);
            CHECK(i_unpack(&w, exp, 18) == 18);
            CHECK(w.n4 == -8 && w.n12 == -2 && w.n32 == -7 && w.n64 == -2 && w.f == 1.5f);
            CHECK(sizeof w.n4 == 1 && sizeof w.n12 == 2 && sizeof w.n32 == 4 && sizeof w.n64 == 8);
        """)

    def test_int_limits_and_sign_extension(self):
        self.run_c(self.INT_TOML, """
            i_t v = {.n4 = 7, .n12 = 2047, .n32 = INT32_MIN, .n64 = INT64_MAX, .f = -0.0f};
            uint8_t buf[18];
            i_t w;
            i_pack(buf, sizeof buf, &v);
            CHECK(buf[0] == 0x77 && buf[1] == 0xff);
            CHECK(buf[2] == 0x80 && buf[3] == 0 && buf[4] == 0 && buf[5] == 0);
            CHECK(buf[6] == 0x7f && buf[13] == 0xff);
            CHECK(buf[14] == 0x80 && buf[15] == 0 && buf[16] == 0 && buf[17] == 0);
            i_unpack(&w, buf, 18);
            CHECK(w.n4 == 7 && w.n12 == 2047 && w.n32 == INT32_MIN && w.n64 == INT64_MAX);

            /* Out of range values keep their low bits */
            v.n12 = 0x1801;
            i_pack(buf, sizeof buf, &v);
            i_unpack(&w, buf, 18);
            CHECK(w.n12 == -2047);
        """)

    def test_int_float_set_get(self):
        self.run_c(self.INT_TOML, """
            uint8_t buf[18];
            memset(buf, 0, sizeof buf);
            i_set_n12(buf, -1);
            CHECK(buf[0] == 0x0f && buf[1] == 0xff && buf[2] == 0);
            CHECK(i_get_n12(buf) == -1);
            CHECK(i_get_n4(buf) == 0);
            i_set_f(buf, -7.25f);
            CHECK(buf[14] == 0xc0 && buf[15] == 0xe8 && buf[16] == 0 && buf[17] == 0);
            CHECK(i_get_f(buf) == -7.25f);
        """)

    BYTES_TOML = """
        generate = ["struct", "pack", "unpack", "set", "get", "length"]
        [struct.b]
        name = "b"
        field = [
            { name = "a", bits = 8, type = "uint" },
            { name = "id", bytes = 4, type = "bytes" },
            { name = "z", bits = 8, type = "uint" },
        ]
    """

    def test_bytes_pack_unpack_set_get(self):
        self.run_c(self.BYTES_TOML, """
            b_t v = {.a = 0xaa, .id = {1, 2, 3, 4}, .z = 0xbb};
            static const uint8_t exp[6] = {0xaa, 1, 2, 3, 4, 0xbb};
            uint8_t buf[6];
            uint8_t id[4];
            b_t w;
            CHECK(b_pack(buf, sizeof buf, &v) == 6);
            CHECK(memcmp(buf, exp, 6) == 0);
            CHECK(b_unpack(&w, exp, 6) == 6);
            CHECK(memcmp(&w, &v, sizeof w) == 0);
            b_set_id(buf, (const uint8_t[4]){9, 8, 7, 6});
            CHECK(buf[0] == 0xaa && buf[1] == 9 && buf[4] == 6 && buf[5] == 0xbb);
            b_get_id(id, buf);
            CHECK(id[0] == 9 && id[3] == 6);
        """)

    TAIL_TOML = """
        generate = ["struct", "pack", "unpack", "length", "log"]
        logfunc = "test_log"
        includes = ["test_log.h"]
        [struct.t]
        name = "t"
        field = [
            { name = "st", bits = 8, type = "uint" },
            { name = "line", bytes = 2, type = "uint" },
            { name = "text", type = "str" },
        ]
        [struct.d]
        name = "d"
        field = [
            { name = "st", bits = 8, type = "uint" },
            { name = "id", type = "data" },
        ]
        [struct.e]
        name = "e"
        field = [
            { name = "name", type = "str" },
        ]
    """

    def test_tail_pack(self):
        self.run_c(self.TAIL_TOML, """
            t_t v = {.st = 1, .line = 0x0102, .text = "abc", .text_len = 3};
            uint8_t buf[8];
            memset(buf, 0xee, sizeof buf);
            CHECK(T_LEN == 3);
            CHECK(t_pack(buf, sizeof buf, &v) == 6);
            static const uint8_t exp[7] = {1, 1, 2, 'a', 'b', 'c', 0xee};
            CHECK(memcmp(buf, exp, 7) == 0);
            /* Exactly full, then one byte too many */
            CHECK(t_pack(buf, 6, &v) == 6);
            CHECK(t_pack(buf, 5, &v) == -1);
            /* Without a tail, the fixed part */
            v.text_len = 0;
            CHECK(t_pack(buf, 3, &v) == 3);
            CHECK(t_pack(buf, 2, &v) == -1);
        """)

    def test_tail_pack_in_place(self):
        self.run_c(self.TAIL_TOML, """
            uint8_t buf[8];
            memcpy(&buf[T_LEN], "xyz", 3);
            t_t v = {.st = 2, .line = 3, .text = (const char *) &buf[T_LEN], .text_len = 3};
            CHECK(t_pack(buf, sizeof buf, &v) == 6);
            static const uint8_t exp[6] = {2, 0, 3, 'x', 'y', 'z'};
            CHECK(memcmp(buf, exp, 6) == 0);
        """)

    def test_tail_unpack(self):
        self.run_c(self.TAIL_TOML, """
            static const uint8_t pkt[6] = {7, 0, 9, 'a', 0, 'b'};
            t_t v;
            d_t w;
            e_t x;
            CHECK(t_unpack(&v, pkt, 6) == 6);
            CHECK(v.st == 7 && v.line == 9);
            CHECK(v.text == (const char *) &pkt[3] && v.text_len == 3);
            CHECK(t_unpack(&v, pkt, 3) == 3);
            CHECK(v.text_len == 0);
            CHECK(t_unpack(&v, pkt, 2) == -1);
            CHECK(d_unpack(&w, pkt, 6) == 6);
            CHECK(w.st == 7 && w.id == &pkt[1] && w.id_len == 5);
            CHECK(E_LEN == 0);
            CHECK(e_unpack(&x, pkt, 6) == 6);
            CHECK(x.name == (const char *) pkt && x.name_len == 6);
            CHECK(e_unpack(&x, pkt, 0) == 0 && x.name_len == 0);
        """)

    def test_tail_unpack_too_long(self):
        self.run_c(self.TAIL_TOML, """
            static uint8_t big[65536 + 3];
            t_t v;
            CHECK(t_unpack(&v, big, 65535 + 3) == 65535 + 3);
            CHECK(v.text_len == 65535);
            CHECK(t_unpack(&v, big, 65536 + 3) == -1);
        """)

    def test_tail_log(self):
        out = self.run_c(self.TAIL_TOML, """
            t_t v = {.st = 1, .line = 2, .text = "hello world", .text_len = 5};
            d_t w = {.st = 3, .id = (const uint8_t *) "x", .id_len = 1};
            t_log(&v);
            d_log(&w);
        """)
        self.assertEqual(
            out.splitlines()[:4],
            ["st         = 0x01", "line       = 0x0002", "text       = hello", "st         = 0x03"],
        )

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
                { name = "i", bits = 12, type = "int" },
                { name = "f", bytes = 4, type = "float" },
            ]
        """, """
            l_t v = {0x12, 0x3456, 0x789abcde, 0x0123456789abcdefull, "abcd", 0x7f, -5, 1.0f};
            l_log(&v);
        """)
        self.assertEqual(
            out.splitlines(),
            [
                "a8         = 0x12",
                "a16        = 0x3456",
                "a32        = 0x789abcde",
                "a64        = 0x0123456789abcdef",
                "s          = abcd",
                "tail       = 0x7f",
                "i          = -5",
                "fails=0",
            ],
        )


if __name__ == "__main__":
    unittest.main()
