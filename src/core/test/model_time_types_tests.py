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
Tests that the compiler refuses a mix of the model time (core/model_time.h) and
the RTOS time (integration/rtos_time.h, and ticks), which are two clocks.

Run with:
    python3 -I src/core/test/model_time_types_tests.py
"""

import os
import subprocess
import unittest

SRC = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

# tick stands for rtos_tick_t, which is an integer of 32 bits on the boards and of 64 bits on the native target
PROGRAM = """
#include "core/model_time.h"
#include "integration/rtos_time.h"

void check(model_time_t time, model_time_t last, {tick} tick);
void check(model_time_t time, model_time_t last, {tick} tick)
{{
    {statement}
}}
"""

SEPARATE = [
    "(void) model_time_elapsed_us(time, last);",
    "last = model_time_now();",
    "(void) (rtos_time_us() - (uint32_t) tick);",
]

MIXED = [
    "(void) model_time_elapsed_us(time, tick);",
    "(void) model_time_elapsed_us(rtos_time_us(), last);",
    "(void) model_time_elapsed_sec(time, tick);",
    "(void) model_time_get_ms(tick);",
    "last = tick;",
    "last = rtos_time_us();",
    "tick = time;",
    "tick = ({tick}) time;",
    "(void) (time - tick);",
    "(void) (time < tick);",
    "(void) (time == tick);",
    "rtos_busy_wait_us(time);",
]


def compile_statement(statement, tick):
    program = PROGRAM.format(statement=statement.format(tick=tick), tick=tick)
    return subprocess.run(
        ["gcc", "-std=gnu11", "-fsyntax-only", "-I", SRC, "-x", "c", "-"],
        input=program,
        capture_output=True,
        text=True,
        env={**os.environ, "LC_ALL": "C"},
    )


class ModelTimeTypesTest(unittest.TestCase):
    def test_each_clock_by_itself_compiles(self):
        for tick in ("uint32_t", "uint64_t"):
            for statement in SEPARATE:
                with self.subTest(statement=statement, tick=tick):
                    result = compile_statement(statement, tick)
                    self.assertEqual(result.returncode, 0, result.stderr)

    def test_mix_does_not_compile(self):
        for tick in ("uint32_t", "uint64_t"):
            for statement in MIXED:
                with self.subTest(statement=statement, tick=tick):
                    result = compile_statement(statement, tick)
                    self.assertNotEqual(result.returncode, 0)
                    # Refused for the types, not for a mistake in the program
                    self.assertRegex(
                        result.stderr,
                        "incompatible type|invalid operands|aggregate value used",
                    )


if __name__ == "__main__":
    unittest.main()
