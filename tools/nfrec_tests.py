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
Tests for nfrec.py: the example of docs/record_format.md, which
src/core/test/nfrec_test.c checks too, files cut at every length, malformed
files, and tables in both directions.

Run with:
    python3 -I tools/nfrec_tests.py
"""

import io
import os
import re
import subprocess
import sys
import tempfile
import unittest

TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
import nfrec  # noqa: E402

DOC = os.path.join(TOOLS, "..", "docs", "record_format.md")
C_TEST = os.path.join(TOOLS, "..", "src", "core", "test", "nfrec_test.c")

EXAMPLE = nfrec.Record(
    [nfrec.Channel("gyro.x"), nfrec.Channel("armed", "bool"), nfrec.Channel("n", "int")],
    [nfrec.Sample(0, 0, (1.5, 1, -7)), nfrec.Sample(3, 751, (-0.5, 0, 8))],
    "fast", 0.000125, 2, bytes(range(0x10, 0x24)), bytes([0xc0] * 32), bytes([0xd0] * 32))

# Bytes of the header and of a sample of the example
HEADER = 129
SAMPLE = 20


def changed(offset, data):
    """Returns the example with other bytes at an offset."""
    file = bytearray(nfrec.encode(EXAMPLE))
    file[offset:offset + len(data)] = data
    return bytes(file)


class ExampleTest(unittest.TestCase):
    def test_document(self):
        with open(DOC, encoding="utf-8") as file:
            block = re.search(r"## Example.*?```\n(.*?)```", file.read(), re.DOTALL)[1]
        self.assertEqual(nfrec.encode(EXAMPLE), bytes.fromhex(block))

    def test_c_test(self):
        with open(C_TEST, encoding="utf-8") as file:
            block = re.search(r"nfrec_test_file\[\] = \{(.*?)\};", file.read(), re.DOTALL)[1]
        self.assertEqual(nfrec.encode(EXAMPLE), bytes(int(word, 16) for word in re.findall(r"0x\w\w", block)))

    def test_round_trip(self):
        record = nfrec.decode(nfrec.encode(EXAMPLE))
        self.assertEqual(nfrec.encode(record), nfrec.encode(EXAMPLE))
        self.assertEqual(record.samples, EXAMPLE.samples)
        self.assertEqual(record.channels, EXAMPLE.channels)
        self.assertEqual(record.build_id, EXAMPLE.build_id)


class DecodeTest(unittest.TestCase):
    def assert_refused(self, data, text):
        with self.assertRaises(nfrec.RecordError) as caught:
            nfrec.decode(data)
        self.assertEqual(str(caught.exception), f"[format error]: {text}")

    def test_cut_anywhere(self):
        data = nfrec.encode(EXAMPLE)
        for size in range(HEADER):
            self.assert_refused(data[:size], "Truncated header")
        for size in range(HEADER, len(data) + 1):
            self.assertEqual(nfrec.decode(data[:size]).samples, EXAMPLE.samples[:(size - HEADER) // SAMPLE])

    def test_malformed(self):
        for offset, data, text in (
                (0, b"\x88", "Invalid magic"),
                (6, b"\n", "Invalid magic"),
                (8, b"\0\2", "Unsupported version"),
                (10, b"\0\x6e", "Invalid header"),
                (12, b"\x15", "Invalid header"),
                (97, b"\x7f\xc0\0\0", "Invalid header"),
                (97, b"\xb9\x03\x12\x6f", "Invalid header"),
                (101, b"\0\0\0\0", "Invalid header"),
                (105, b"\0", "Invalid header"),
                (105, b"\4", "Invalid header"),
                (106, b"\x41", "Invalid header"),
                (108, b"\0", "Invalid name"),
                (111, b"\0", "Invalid channel"),
                (111, b"\4", "Invalid channel"),
                (112, b"\0", "Invalid name"),
                (114, b"\xff", "Invalid name, expected UTF-8"),
                (HEADER + 4, b"\0\0\0\1", "Invalid time of first sample"),
                (HEADER + 12, b"\0\0\0\2", "Invalid bool in sample 0"),
                (HEADER + SAMPLE + 12, b"\1\0\0\0", "Invalid bool in sample 3"),
                (HEADER + SAMPLE, b"\0\0\0\0", "Invalid sample number 0"),
                (HEADER + SAMPLE, b"\x80\0\0\0", "Invalid sample number 2147483648")):
            with self.subTest(offset=offset, data=data):
                self.assert_refused(changed(offset, data), text)

    def test_later_fields_skipped(self):
        """Bytes between the channels and the position in the header size belong to a later version."""
        data = nfrec.encode(EXAMPLE)
        longer = data[:10] + (HEADER + 3).to_bytes(2, "big") + data[12:HEADER] + b"new" + data[HEADER:]
        self.assertEqual(nfrec.decode(longer).samples, EXAMPLE.samples)

    def test_number_wraps(self):
        record = nfrec.Record([nfrec.Channel("a")], [nfrec.Sample(2**32 - 1, 0, (0.0,)), nfrec.Sample(0, 1, (0.0,))])
        self.assertEqual(nfrec.decode(nfrec.encode(record)).samples, record.samples)


class EncodeTest(unittest.TestCase):
    def test_refused(self):
        channel = nfrec.Channel("a")
        for record, text in (
                (nfrec.Record([]), "Invalid channel count 0"),
                (nfrec.Record([channel, channel]), "Duplicate channel name"),
                (nfrec.Record([nfrec.Channel("n" * 65)]), f"Invalid name '{'n' * 65}'"),
                (nfrec.Record([nfrec.Channel("")]), "Invalid name ''"),
                (nfrec.Record([channel], decimation=0), "Invalid header")):
            with self.subTest(text=text), self.assertRaises(nfrec.RecordError) as caught:
                nfrec.encode(record)
            self.assertEqual(caught.exception.args[1], text)
        with self.assertRaises(nfrec.RecordError):
            nfrec.encode(nfrec.Record([channel], [nfrec.Sample(0, 0, (1.0,)), nfrec.Sample(1, 2**32, (1.0,))]))

    def test_name_of_64_bytes(self):
        name = "å" * 32
        self.assertEqual(nfrec.decode(nfrec.encode(nfrec.Record([nfrec.Channel(name)]))).channels[0].name, name)


class TableTest(unittest.TestCase):
    def table(self, text, types=None):
        return nfrec.read_csv(io.StringIO(text), types or {})

    def test_to_csv(self):
        out = io.StringIO()
        nfrec.write_csv(EXAMPLE, out)
        self.assertEqual(out.getvalue(), "number,time_us,gyro.x,armed,n\n0,0,1.5,1,-7\n3,751,-0.5,0,8\n")

    def test_round_trip(self):
        out = io.StringIO()
        nfrec.write_csv(EXAMPLE, out)
        record = self.table(out.getvalue(), {"armed": "bool", "n": "int"})
        self.assertEqual(record.samples, EXAMPLE.samples)
        self.assertEqual(record.channels, EXAMPLE.channels)

    def test_float_text(self):
        for raw in (0x3dcccccd, 0x00000001, 0x7f7fffff, 0x3f800001, 0x80000000, 0x7f800000):
            value = nfrec.struct.unpack(">f", raw.to_bytes(4, "big"))[0]
            text = nfrec.value_text(value, "float")
            self.assertEqual(nfrec.struct.pack(">f", float(text)), raw.to_bytes(4, "big"), text)
        self.assertEqual(nfrec.value_text(nfrec.struct.unpack(">f", b"\x3d\xcc\xcc\xcd")[0], "float"), "0.1")

    def test_seconds(self):
        record = self.table("time,a\n0,1\n0.000333,2\n1.1,3\n")
        self.assertEqual([sample.time_us for sample in record.samples], [0, 333, 1099667])
        self.assertEqual([sample.number for sample in record.samples], [0, 1, 2])

    def test_refused(self):
        for text, error in (
                ("", "Invalid table header, expected number (optional), time_us or time, and channels"),
                ("time_us\n", "Invalid table header, expected number (optional), time_us or time, and channels"),
                ("time_us,a\n5,1\n", "Invalid time of first sample, expected 0, line 2"),
                ("time_us,a\n0,1\n2,1\n1,1\n", "Time before that of the previous sample, line 4"),
                ("time_us,a\n0,x\n", "Invalid float 'x', line 2"),
                ("time_us,a\n0\n", "Values 1, need 2, line 2"),
                ("time,a\nnan,1\n", "Invalid time 'nan', line 2")):
            with self.subTest(text=text), self.assertRaises(nfrec.RecordError) as caught:
                self.table(text)
            self.assertEqual(str(caught.exception), f"[format error]: {error}")
        with self.assertRaises(nfrec.RecordError):
            self.table("time_us,a\n0,1\n", {"b": "int"})
        for text in ("2", "-1"):
            with self.subTest(text=text), self.assertRaises(nfrec.RecordError) as caught:
                self.table(f"time_us,a\n0,1\n1,{text}\n", {"a": "bool"})
            self.assertEqual(str(caught.exception), f"[format error]: Invalid bool '{text}', expected 0 or 1, line 3")


class CommandTest(unittest.TestCase):
    def run_tool(self, *args):
        return subprocess.run([sys.executable, "-I", os.path.join(TOOLS, "nfrec.py"), *args], capture_output=True,
                              text=True, check=False)

    def test_commands(self):
        with tempfile.TemporaryDirectory() as directory:
            table = os.path.join(directory, "in.csv")
            record = os.path.join(directory, "in.nfrec")
            with open(table, "w", encoding="utf-8") as file:
                file.write("time,a,b\n0,0,1\n0.5,2.5,0\n")
            res = self.run_tool("from-csv", "--type", "b=bool", "--schedule", "ctrl", "--period", "0.001", table, record)
            self.assertEqual((res.returncode, res.stderr), (0, ""))
            res = self.run_tool("to-csv", record)
            self.assertEqual((res.returncode, res.stdout), (0, "number,time_us,a,b\n0,0,0,1\n1,500000,2.5,0\n"))
            res = self.run_tool("info", record)
            self.assertIn("schedule:   ctrl\nperiod:     0.001 s\ndecimation: 1\n", res.stdout)
            self.assertIn("samples:    2 over 500000 us, 0 missing in 0 gaps\n", res.stdout)

    def test_step(self):
        with tempfile.TemporaryDirectory() as directory:
            record = os.path.join(directory, "step.nfrec")
            for args, table in (
                    (("--at", "0.1"), "0,0,0\n1,100000,1\n"),
                    (("--from", "-0.5", "--to", "2", "--at", "0.25"), "0,0,-0.5\n1,250000,2\n"),
                    (("--at", "0"), "0,0,1\n")):
                res = self.run_tool("step", *args, "setpoint", record)
                self.assertEqual((res.returncode, res.stderr), (0, ""))
                self.assertEqual(self.run_tool("to-csv", record).stdout, "number,time_us,setpoint\n" + table)
            for args, table in (((), "0,0,0\n1,200000,1\n"), (("--from", "1", "--to", "0"), "0,0,1\n1,200000,0\n")):
                res = self.run_tool("step", "--type", "bool", "--at", "0.2", *args, "arm", record)
                self.assertEqual((res.returncode, res.stderr), (0, ""))
                self.assertEqual([channel.type for channel in nfrec.read(record).channels], ["bool"])
                self.assertEqual(self.run_tool("to-csv", record).stdout, "number,time_us,arm\n" + table)
            for value, end in (("2", ", expected 0 or 1"), ("0.5", ""), ("true", "")):
                res = self.run_tool("step", "--type", "bool", "--to", value, "--at", "0.2", "arm", record)
                self.assertEqual((res.returncode, res.stderr), (1, f"[format error]: Invalid bool '{value}'{end}\n"))
            for at in ("-1", "x", "5000"):
                res = self.run_tool("step", "--at=" + at, "setpoint", record)
                self.assertEqual((res.returncode, res.stderr.count("error]: ")), (1, 1))

    def test_errors(self):
        with tempfile.TemporaryDirectory() as directory:
            missing = os.path.join(directory, "missing")
            res = self.run_tool("info", missing)
            self.assertEqual(
                (res.returncode, res.stderr), (1, f"[io error]: Cannot access {missing}: No such file or directory\n"))
            res = self.run_tool("info", __file__)
            self.assertEqual((res.returncode, res.stderr), (1, "[format error]: Invalid magic\n"))


if __name__ == "__main__":
    unittest.main()
