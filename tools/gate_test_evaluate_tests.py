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
Tests for gate_test_evaluate.py: the verdicts on a made-up log and program.

Run with:
    python3 -I tools/gate_test_evaluate_tests.py
"""

import os
import re
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gate_test_evaluate as ev  # noqa: E402

BUILD = "ab" * 20

# The gate of gate.c, as llvm-objdump prints it
GATE = """
00002000 <gate_enter>:
    2000:      \tsvc\t#0x1

00002002 <gate_entered>:
    2002:      \tstr.w\tlr, [r12, #0x4]
    2006:      \tmov\tlr, sp
    2008:      \tstr.w\tlr, [r12]
    200c:      \tldr.w\tlr, [r12, #0x8]
    2010:      \tmov\tsp, lr
    2012:      \tcpsie i
    2014:      \tpush.w\t{r12, lr}
    2018:      \tldr.w\tlr, [r12, #0xc]
    201c:      \tblx\tlr
    201e:      \tpop.w\t{r12, lr}
    2022:      \tmrs\tr3, control
    2026:      \torr\tr3, r3, #0x1
    202a:      \tldr.w\tlr, [r12, #0x4]
    202e:      \tldr.w\tr2, [r12]
    2032:      \tmov\tsp, r2
    2034:      \tmsr\tcontrol, r3
    2038:      \tisb\tsy
    203c:      \tbx\tlr
"""

CODE = ev.Code(
    build=BUILD,
    symbols={
        "gate_enter": (0x2000, 2),
        "gate_entered": (0x2002, 0),
        "gate_end": (0x203E, 0),
        "platform_heap_fast": (0x20001000, 0x2000),
        "gate_test_stage_probe": (0x08001000, 0x40),
        "gate_test_kernel_word": (0x20000800, 4),
    },
    gate=ev.parse_gate(GATE),
    checks={"SVC_Handler": {0x20A2}, "PendSV_Handler": {0x2174}},
)

PLACES = {
    "any": 0x08001000,
    "none": 0,
    "check of SVC_Handler": 0x20A2,
    "check of PendSV_Handler": 0x2174,
    "gate_test_stage_probe": 0x08001020,
    "gate_entered": 0x2002,
}
MMFAR = {"": 0, "gate": 0x20001004, "gate_test_kernel_word": 0x20000800}


def words(addresses):
    value = sum(1 << (address - 0x2000) // 2 for address in addresses)
    return " ".join(f"{value >> 32 * i & 0xFFFFFFFF:08x}" for i in range(4))


def hits():
    """All instructions with an interrupt that can come there."""
    return {address for address, _ in CODE.gate} - CODE.masked - set(CODE.get_pairs(ev.CORTEX_M7))


def make_log(core=ev.CORTEX_M7):
    lines = [
        f"begin: build {BUILD} core {core:x} cases {len(ev.CASE_NAMES)} clock 216000000",
        "tasks: stage 3 firmware 2",
        "waits: events 50 timeouts 50 stage 100 firmware 100 wrong 0",
        "cycles: calls 100 gate 20500 direct 1500",
        "copies: bytes 15 calls 100 read 5000 write 5200 plain 4000",
        "switches: count 2000 port 1400000 rule 1390000",
    ]
    number = 0
    for handler, irq in (("rule", "interrupt"), ("rule", "switch"), ("rule", "attack"), ("saved", "attack")):
        for caller, body in ev.COMBINATIONS:
            frames = 990 if caller == "fp" else 100 if body == "fp" else 0
            attacks = 700 if irq == "attack" else 0
            wrote = 5 if handler == "saved" else 0
            lines += [
                f"pass {number}: {handler} {irq} caller {caller} body {body}",
                f"pass {number}: irqs 1000 other 10 fp {frames} calls {1000 - attacks} wrong 0 "
                "delay_min 20 delay_max 110",
                f"pass {number}: attacks {attacks} in_gate {990 - attacks if attacks else 0} probes {attacks} "
                f"privileged {wrote} wrote {wrote} faults {attacks - wrote}",
                f"pass {number}: hits {words(hits())} window {words({0x2034})}",
            ]
            number += 1
    lines.append(
        "case 0 main: continued exception 0 return 00000000 cfsr 00000000 hfsr 00000000 mmfar 00000000 pc 00000000 "
        "probes 9 privileged 0 changed 0 handler 0"
    )
    expected = [fault for cases in ev.CASES.values() for fault in cases.values()]
    for number, (name, fault) in enumerate(zip(ev.CASE_NAMES, expected), 1):
        if isinstance(fault, dict):
            fault = fault[core]
        if isinstance(fault, ev.Continued):
            lines.append(
                f"case {number} {name}: continued exception 0 return 00000000 cfsr 00000000 hfsr 00000000 "
                "mmfar 00000000 pc 00000000 probes 0 privileged 0 changed 0 handler 0"
            )
        else:
            lines.append(
                f"case {number} {name}: fault exception {fault.exception} return fffffff1 cfsr {fault.cfsr:08x} "
                f"hfsr {fault.hfsr:08x} mmfar {MMFAR[fault.mmfar]:08x} pc {PLACES[fault.place]:08x} "
                f"probes {fault.probes} privileged 0 changed 0 handler 0"
            )
    lines.append(f"end: cases {len(ev.CASE_NAMES)}")
    return "".join(f"gate-test: {line}\r\n" for line in lines)


def results(log):
    return {test: verdict.result for test, verdict in ev.evaluate(ev.parse(log), CODE).items()}


class EvaluateTest(unittest.TestCase):
    def setUp(self):
        self.log = make_log()

    def change(self, pattern, replacement, count=1):
        log, found = re.subn(pattern, replacement, self.log, count=count)
        self.assertGreater(found, 0, pattern)
        return results(log)

    def assert_only(self, found, expected):
        """Checks that the tests of `expected` have these results, and all others pass."""
        self.assertEqual(found, {test: expected.get(test, ev.PASS) for test in found})

    def test_complete_log_passes(self):
        self.assert_only(results(self.log), {})
        self.assertEqual(len(results(self.log)), len(ev.TITLES))

    def test_other_output_around_lines(self):
        self.assert_only(results("\n\xff noise\n" + self.log.replace("gate-test: ", "  1.234 \ufffdgate-test: ")), {})

    def test_last_series_counts(self):
        cut = "".join(self.log.splitlines(keepends=True)[:20])
        self.assert_only(results(cut + self.log), {})
        self.assertEqual(results(self.log + cut)["LOG"], ev.FAIL)

    def test_every_truncation_fails(self):
        lines = self.log.splitlines(keepends=True)
        for count in range(len(lines)):
            self.assertEqual(results("".join(lines[:count]))["LOG"], ev.FAIL, count)
        # Inside of the last line
        self.assertEqual(results(self.log[:-8])["LOG"], ev.FAIL)

    def test_every_missing_line_does_not_pass(self):
        lines = self.log.splitlines(keepends=True)
        for i, line in enumerate(lines):
            found = results("".join(lines[:i] + lines[i + 1:]))
            self.assertNotEqual(set(found.values()), {ev.PASS}, line)

    def test_other_build(self):
        self.assert_only(self.change(BUILD, "cd" * 20), {"LOG": ev.FAIL})

    def test_stop(self):
        found = results("gate-test: stop: [debug error]: Debugger connected\r\n")
        self.assertEqual(found["LOG"], ev.FAIL)
        self.assertNotIn(ev.PASS, found.values())

    def test_probe_with_privilege(self):
        found = self.change(r"(pass 8: .*) privileged 0 wrote 0 faults 700", r"\1 privileged 1 wrote 1 faults 699")
        self.assert_only(found, {"T1": ev.FAIL, "T3": ev.FAIL})

    def test_blind_control(self):
        found = self.change(r"(pass 12: .*) privileged 5 wrote 5 faults 695", r"\1 privileged 0 wrote 0 faults 700")
        self.assert_only(found, {"T1": ev.NOT_SHOWN})

    def test_changed_register(self):
        self.assert_only(self.change(r"(pass 0: .*) wrong 0", r"\1 wrong 1"), {"T2": ev.FAIL, "T3": ev.FAIL})
        self.assert_only(self.change(r"(pass 4: .*) wrong 0", r"\1 wrong 1"), {"T1": ev.FAIL, "T3": ev.FAIL})

    def test_missing_instruction(self):
        # Another pass of the same kind has hit it, so only the combination is incomplete
        found = self.change(r"pass 0: hits \S+ \S+ \S+ \S+", f"pass 0: hits {words(hits() - {0x2034})}")
        self.assert_only(found, {"T3": ev.NOT_SHOWN})
        found = self.change(r"pass ([0-3]): hits \S+ \S+ \S+ \S+", rf"pass \1: hits {words(hits() - {0x2034})}", 4)
        self.assert_only(found, {"T2": ev.NOT_SHOWN, "T3": ev.NOT_SHOWN})

    def test_no_window(self):
        found = self.change(r"(pass (?:8|9|10|11): .*) window .*", rf"\1 window {words(set())}", 4)
        self.assert_only(found, {"T1": ev.NOT_SHOWN, "T3": ev.NOT_SHOWN})

    def test_hit_behind_the_mask(self):
        found = self.change(r"pass 0: hits \S+ \S+ \S+ \S+", f"pass 0: hits {words(hits() | {0x2008})}")
        self.assert_only(found, {"T2": ev.FAIL, "T3": ev.FAIL})

    def test_pair_is_named_and_may_be_hit(self):
        self.assertEqual(set(CODE.get_pairs(ev.CORTEX_M7)), {0x202A})
        self.assertEqual(CODE.masked, {0x2002, 0x2006, 0x2008, 0x200C, 0x2010, 0x2012})
        found = self.change(r"pass 0: hits \S+ \S+ \S+ \S+", f"pass 0: hits {words(hits() | {0x202A})}")
        self.assert_only(found, {})

    def test_size_of_frames(self):
        self.assert_only(self.change(r"(pass 0: .*) fp 0 calls", r"\1 fp 1 calls"), {"T3": ev.NOT_SHOWN})

    def test_waits_and_tasks(self):
        self.assert_only(self.change("wrong 0", "wrong 1"), {"T4": ev.FAIL})
        self.assert_only(self.change("timeouts 50", "timeouts 49"), {"T4": ev.FAIL})
        self.assert_only(self.change("stage 3 firmware 2", "stage 2 firmware 2"), {"T5": ev.FAIL})
        self.assert_only(self.change("stage 3 firmware 2", "stage 3 firmware 3"), {"T5": ev.FAIL})

    def test_cases(self):
        for pattern, replacement, test in (
            (r"number_range: fault", "number_range: continued", "T6"),
            (r"number_range: fault", "number_range: none", "T6"),
            (r"(svc_body: .*) pc 000020a2", r"\1 pc 000020a4", "T6"),
            (r"(behind_svc: .*) mmfar 20001004", r"\1 mmfar 20000004", "T6"),
            (r"(call_kernel: .*) changed 0", r"\1 changed 1", "T7"),
            (r"call_free_208: continued", "call_free_208: fault", "T7"),
            (r"(switch_free_128: .*) pc 00002174", r"\1 pc 000020a2", "T7"),
            (r"(frame_fp: .*) privileged 0", r"\1 privileged 1", "T8"),
            (r"(frame_reserved: .*) cfsr 00040000", r"\1 cfsr 00020000", "T8"),
            (r"(write_kernel: .*) handler 0", r"\1 handler 1", "T9"),
        ):
            self.assert_only(self.change(pattern, replacement), {test: ev.FAIL})

    def test_order_of_exceptions(self):
        # Each core has one order when it cannot store the frame of an SVC
        m7, m4 = make_log(), make_log(ev.CORTEX_M4)
        instruction = {"T1": ev.NOT_SHOWN, "T2": ev.NOT_SHOWN, "T3": ev.NOT_SHOWN}
        self.assert_only(results(m4), instruction)
        self.assert_only(results(m7.replace("core c27", "core c24")), {**instruction, "T7": ev.FAIL})
        self.assert_only(results(m4.replace("core c24", "core c27")), {"T7": ev.FAIL})
        self.assertEqual(results(m7.replace("core c27", "core d21"))["LOG"], ev.FAIL)
        self.log = m4
        self.assert_only(self.change(r"(call_kernel: .*) cfsr 00000010", r"\1 cfsr 00000000"), {**instruction, "T7": ev.FAIL})

    def test_first_start_with_fault(self):
        self.assert_only(self.change("main: continued", "main: fault"), {"LOG": ev.FAIL})

    def test_unknown_line(self):
        self.assert_only(self.change("gate-test: cycles", "gate-test: circles"), {"LOG": ev.FAIL})


if __name__ == "__main__":
    unittest.main()
