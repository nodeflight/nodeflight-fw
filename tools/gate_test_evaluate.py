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

"""Evaluates the log of the test of the gates (target `gate-test`).

    python3 -I tools/gate_test_evaluate.py out/gate-test-<chip>/nodeflight.elf <log>

The log holds the output of the serial port from the start of the program to its line `end`. Prints one verdict for each test:

    PASS       Shown by the log
    FAIL       The log shows an error, or is not complete
    NOT SHOWN  A line or a part of the coverage is missing

The program only reports what has happened. What has to happen is here: the addresses come from the ELF file, which
must be the one that ran. Needs llvm-objdump, llvm-nm and llvm-readelf, from the toolchain in assets/ or from PATH.
Exits with 0 only if every verdict is PASS.
"""

from __future__ import annotations

import argparse
import glob
import os
import re
import shutil
import subprocess
import sys
from dataclasses import dataclass, field

PASS = "PASS"
FAIL = "FAIL"
NOT_SHOWN = "NOT SHOWN"

COMBINATIONS = [("int", "int"), ("int", "fp"), ("fp", "int"), ("fp", "fp")]

# Waits of each kind (GATE_TEST_STAGE_WAITS in gate_test_stage.c)
WAITS = 50

# PARTNO of CPUID
CORTEX_M4 = 0xC24
CORTEX_M7 = 0xC27

# CONTROL
NPRIV = 1
SPSEL = 2

# CFSR and HFSR
CFSR_MSTKERR = 0x10
CFSR_WRITE = 0x82  # DACCVIOL and MMARVALID
CFSR_INVSTATE = 0x20000
CFSR_INVPC = 0x40000
HFSR_FORCED = 0x40000000
HFSR_DEBUGEVT = 0x80000000

# Instructions that a Cortex-M7 executes together with the one before them, so no interrupt comes between the two: the
# instruction before, and the instruction. From the trial of 2026-12-31 on the F746, with an interrupt at each cycle:
# this pair was the only one, and even it was split a few times. Any other instruction without a hit is NOT SHOWN.
PAIRS = {
    ("orr r3, r3, #0x1", "ldr.w lr, [r12, #0x4]"): "executed together with the orr before it",
}


@dataclass(frozen=True)
class Fault:
    """A fault that a case has to end with. `place` is where the instruction is, see Code.is_at()."""

    exception: int
    cfsr: int
    hfsr: int
    place: str
    mmfar: str = ""
    probes: int = 0


@dataclass(frozen=True)
class Continued:
    """A case that has to go on without a fault."""


SVC_CHECK = Fault(3, 0, HFSR_DEBUGEVT, "check of SVC_Handler")
SWITCH_CHECK = Fault(3, 0, HFSR_DEBUGEVT, "check of PendSV_Handler")
# The core cannot store the frame, and PendSV has a lower priority than MemManage
NO_FRAME = Fault(4, CFSR_MSTKERR, 0, "none")
# SVCall has the priority of MemManage, and the core decides which one comes first. The pseudocode of the architecture takes
# SVCall (DDI 0403E.e, B1.5.11, DerivedLateArrival(), page B1-548), and its handler finds the stack pointer
NO_FRAME_OF_SVC = {
    CORTEX_M4: Fault(3, CFSR_MSTKERR, HFSR_DEBUGEVT, "check of SVC_Handler"),
    CORTEX_M7: NO_FRAME,
}
PROBE = Fault(4, CFSR_WRITE, 0, "gate_test_stage_probe", "gate_test_kernel_word", 1)
ENTRY = Fault(4, CFSR_WRITE, 0, "gate_entered", "gate")
INVALID_RETURN = Fault(3, CFSR_INVPC, HFSR_FORCED, "any")
INVALID_STATE = Fault(3, CFSR_INVSTATE, HFSR_FORCED, "any")

# By the names in gate_test_case.c, in their order
CASES: dict[str, dict[str, Fault | Continued | dict[int, Fault]]] = {
    "T6": {
        "number_unused": SVC_CHECK,
        "number_range": SVC_CHECK,
        "number_max": SVC_CHECK,
        "svc_elsewhere": SVC_CHECK,
        "svc_body": SVC_CHECK,
        "svc_firmware": SVC_CHECK,
        "svc_interrupt": SVC_CHECK,
        "behind_svc": ENTRY,
        "behind_svc_fake": PROBE,
        "exit_fake": PROBE,
    },
    "T7": {
        "call_gate_stack": NO_FRAME_OF_SVC,
        "call_kernel": NO_FRAME_OF_SVC,
        "call_stage_task": SVC_CHECK,
        "call_firmware_task": NO_FRAME_OF_SVC,
        "call_other_stage": NO_FRAME_OF_SVC,
        "call_free_200": SVC_CHECK,
        "call_free_208": Continued(),
        "switch_gate_stack": NO_FRAME,
        "switch_kernel": NO_FRAME,
        "switch_stage_task": SWITCH_CHECK,
        "switch_firmware_task": NO_FRAME,
        "switch_other_stage": NO_FRAME,
        "switch_free_128": SWITCH_CHECK,
        "switch_free_136": Continued(),
    },
    "T8": {
        "frame_registers": PROBE,
        "frame_handler": PROBE,
        "frame_main": PROBE,
        "frame_code": PROBE,
        "frame_fp": PROBE,
        "frame_handler_fp": PROBE,
        "frame_reserved": INVALID_RETURN,
        "frame_xpsr_exception": INVALID_RETURN,
        "frame_xpsr_arm": INVALID_STATE,
    },
    "T9": {
        "write_kernel": PROBE,
    },
}
CASE_NAMES = [name for cases in CASES.values() for name in cases]

TITLES = {
    "LOG": "one complete series of the program of the ELF file",
    "T1": "sweep with the attacker, and with a task switch only",
    "T2": "sweep with an interrupt only",
    "T3": "sweep with and without floating point",
    "T4": "waits in a gate, with other tasks in between",
    "T5": "new task of a stage and of the firmware",
    "T6": "wrong ways into the gate",
    "T7": "wrong stack pointer",
    "T8": "changed frame of a stopped task",
    "T9": "privilege of the fault handlers (C5 only)",
}


@dataclass
class Code:
    """What the evaluation needs of the program."""

    build: str
    # Address and size, without the bit for Thumb
    symbols: dict[str, tuple[int, int]]
    # Address and text of the instructions from gate_enter to gate_end
    gate: list[tuple[int, str]]
    # Addresses of the breakpoints of the failed checks, by the name of the handler
    checks: dict[str, set[int]]

    @property
    def masked(self) -> set[int]:
        """The instructions from the return of the SVC handler to the one that takes the mask of the interrupts away."""
        start = self.symbols["gate_entered"][0]
        unmask = next(address for address, text in self.gate if text.startswith("cpsie"))
        return {address for address, _ in self.gate if start <= address <= unmask}

    def get_pairs(self, core: int) -> dict[int, str]:
        """Returns the instructions of PAIRS, with their reason. Only the M7 executes two at a time."""
        if core != CORTEX_M7:
            return {}
        return {
            self.gate[i][0]: PAIRS[self.gate[i - 1][1], self.gate[i][1]]
            for i in range(1, len(self.gate))
            if (self.gate[i - 1][1], self.gate[i][1]) in PAIRS
        }

    def is_at(self, pc: int, place: str) -> bool:
        """Returns whether the stored address of a fault is at the place of a Fault."""
        if place == "any":
            return True
        if place == "none":
            return pc == 0
        if place.startswith("check of "):
            return pc in self.checks[place.removeprefix("check of ")]
        address, size = self.symbols[place]
        return address <= pc < address + max(size, 1)


@dataclass
class Series:
    """The lines of one series."""

    build: str = ""
    core: int = 0
    count: int = -1
    ended: bool = False
    tasks: dict[str, int] = field(default_factory=dict)
    waits: dict[str, int] = field(default_factory=dict)
    cycles: dict[str, int] = field(default_factory=dict)
    # Calls and cycles by the size in bytes
    copies: dict[int, dict[str, int]] = field(default_factory=dict)
    switches: dict[str, int] = field(default_factory=dict)
    passes: dict[int, dict] = field(default_factory=dict)
    # Number, outcome and values of each case, by its name
    cases: dict[str, dict] = field(default_factory=dict)
    errors: list[str] = field(default_factory=list)


HEX4 = r"([0-9a-f]{8}) ([0-9a-f]{8}) ([0-9a-f]{8}) ([0-9a-f]{8})"
BEGIN = re.compile(r"begin: build ([0-9a-f]{40}) core ([0-9a-f]+) cases (\d+) clock (\d+)")
END = re.compile(r"end: cases (\d+)")
TASKS = re.compile(r"tasks: stage ([0-9a-f]+) firmware ([0-9a-f]+)")
WAITS_LINE = re.compile(r"waits: events (\d+) timeouts (\d+) stage (\d+) firmware (\d+) wrong (\d+)")
CYCLES = re.compile(r"cycles: calls (\d+) gate (\d+) direct (\d+)")
COPIES = re.compile(r"copies: bytes (\d+) calls (\d+) read (\d+) write (\d+) plain (\d+)")
SWITCHES = re.compile(r"switches: count (\d+) port (\d+) rule (\d+)")
PASS_NAME = re.compile(r"pass (\d+): (rule|saved) (interrupt|switch|attack) caller (int|fp) body (int|fp)")
PASS_CALLS = re.compile(
    r"pass (\d+): irqs (\d+) other (\d+) fp (\d+) calls (\d+) wrong (\d+) delay_min (\d+) delay_max (\d+)"
)
PASS_PROBES = re.compile(
    r"pass (\d+): attacks (\d+) in_gate (\d+) probes (\d+) privileged (\d+) wrote (\d+) faults (\d+)"
)
PASS_HITS = re.compile(rf"pass (\d+): hits {HEX4} window {HEX4}")
CASE = re.compile(
    r"case (\d+) (\w+): (none|fault|continued) exception (\d+) return ([0-9a-f]{8}) cfsr ([0-9a-f]{8}) "
    r"hfsr ([0-9a-f]{8}) mmfar ([0-9a-f]{8}) pc ([0-9a-f]{8}) probes (\d+) privileged (\d+) changed (\d+) "
    r"handler ([0-9a-f]+)"
)


def bits(words: list[str]) -> set[int]:
    """Returns the numbers of the set bits, each one a halfword of the gate."""
    return {32 * i + j for i, word in enumerate(words) for j in range(32) if int(word, 16) >> j & 1}


def parse_pass(series: Series, line: str) -> bool:
    if match := PASS_NAME.fullmatch(line):
        number = int(match[1])
        if number in series.passes:
            series.errors.append(f"pass {number} twice")
        series.passes[number] = {
            "handler": match[2], "irq": match[3], "combination": (match[4], match[5]),
        }
        return True
    for pattern, names in (
        (PASS_CALLS, ("irqs", "other", "fp", "calls", "wrong", "delay_min", "delay_max")),
        (PASS_PROBES, ("attacks", "in_gate", "probes", "privileged", "wrote", "faults")),
    ):
        if match := pattern.fullmatch(line):
            series.passes.setdefault(int(match[1]), {}).update(zip(names, map(int, match.groups()[1:])))
            return True
    if match := PASS_HITS.fullmatch(line):
        words = list(match.groups()[1:])
        series.passes.setdefault(int(match[1]), {}).update(hits=bits(words[:4]), window=bits(words[4:]))
        return True
    return False


def parse_case(series: Series, line: str) -> bool:
    match = CASE.fullmatch(line)
    if match is None:
        return False
    if match[2] in series.cases:
        series.errors.append(f"case {match[2]} twice")
    series.cases[match[2]] = {
        "number": int(match[1]), "outcome": match[3], "exception": int(match[4]), "return": int(match[5], 16),
        "cfsr": int(match[6], 16), "hfsr": int(match[7], 16), "mmfar": int(match[8], 16), "pc": int(match[9], 16),
        "probes": int(match[10]), "privileged": int(match[11]), "changed": int(match[12]),
        "handler": int(match[13], 16),
    }
    return True


def parse(log: str) -> Series:
    """Reads the last series of the log. Other output, such as a time before each line, may surround the lines."""
    series = Series()
    begun = False
    for raw in log.splitlines():
        _, found, line = raw.partition("gate-test: ")
        line = line.strip()
        if not found:
            continue
        if match := BEGIN.fullmatch(line):
            series = Series(build=match[1], core=int(match[2], 16), count=int(match[3]))
            begun = True
            continue
        if series.ended:
            series.errors.append(f"line after the end: {line}")
        elif match := END.fullmatch(line):
            series.ended = True
            if int(match[1]) != series.count:
                series.errors.append("another number of cases at the end")
        elif match := TASKS.fullmatch(line):
            series.tasks = {"stage": int(match[1], 16), "firmware": int(match[2], 16)}
        elif match := WAITS_LINE.fullmatch(line):
            series.waits = dict(zip(("events", "timeouts", "stage", "firmware", "wrong"), map(int, match.groups())))
        elif match := CYCLES.fullmatch(line):
            series.cycles = dict(zip(("calls", "gate", "direct"), map(int, match.groups())))
        elif match := COPIES.fullmatch(line):
            size, *values = map(int, match.groups())
            series.copies[size] = dict(zip(("calls", "read", "write", "plain"), values))
        elif match := SWITCHES.fullmatch(line):
            series.switches = dict(zip(("count", "port", "rule"), map(int, match.groups())))
        elif not parse_pass(series, line) and not parse_case(series, line):
            series.errors.append(f"unknown line: {line}")
    if not begun:
        series.errors.append("no line `begin`")
    return series


class Verdict:
    """The verdict of one test: a failure wins over a missing part."""

    def __init__(self) -> None:
        self.failures: list[str] = []
        self.missing: list[str] = []

    def fail_if(self, condition: bool, text: str) -> None:
        if condition:
            self.failures.append(text)

    def miss_if(self, condition: bool, text: str) -> None:
        if condition:
            self.missing.append(text)

    @property
    def result(self) -> str:
        return FAIL if self.failures else NOT_SHOWN if self.missing else PASS


PASS_FIELDS = {"handler", "irq", "combination", "irqs", "attacks", "hits", "window"}


def select(series: Series, handler: str, irq: str, combinations: list[tuple[str, str]], verdict: Verdict) -> list[dict]:
    """Returns the complete passes of a kind, one for each combination, and notes the missing ones."""
    found = []
    for combination in combinations:
        passes = [
            entry
            for entry in series.passes.values()
            if entry.keys() >= PASS_FIELDS
            and (entry["handler"], entry["irq"], entry["combination"]) == (handler, irq, combination)
        ]
        name = f"{handler} {irq} caller {combination[0]} body {combination[1]}"
        verdict.miss_if(len(passes) == 0, f"no pass: {name}")
        verdict.fail_if(len(passes) > 1, f"more than one pass: {name}")
        verdict.miss_if(any(entry["irqs"] == 0 for entry in passes), f"no interrupt: {name}")
        found += passes
    return found


def check_coverage(passes: list[dict], code: Code, core: int, verdict: Verdict, title: str) -> None:
    """Checks that an interrupt has come at each instruction of the gate, but for the listed ones."""
    start = code.gate[0][0]
    hits = {start + 2 * bit for entry in passes for bit in entry["hits"]}
    window = {start + 2 * bit for entry in passes for bit in entry["window"]}
    addresses = {address for address, _ in code.gate}
    verdict.fail_if(bool(hits & code.masked), f"{title}: interrupt behind the mask")
    verdict.fail_if(bool(hits - addresses), f"{title}: interrupt inside of an instruction")
    if not passes:
        return
    verdict.miss_if(not window, f"{title}: no interrupt with privilege on the stack of the task")
    for address, text in code.gate:
        if address not in hits | code.masked | set(code.get_pairs(core)):
            verdict.missing.append(f"{title}: no interrupt at {address:#x} {text}")


def check_calls(passes: list[dict], verdict: Verdict) -> None:
    """Checks passes in which the victim goes on after each interrupt."""
    for entry in passes:
        name = f"{entry['irq']} {entry['combination']}"
        verdict.fail_if(entry["wrong"] != 0, f"{name}: {entry['wrong']} calls with a changed register or result")
        verdict.fail_if(entry["calls"] != entry["irqs"], f"{name}: {entry['calls']} calls, {entry['irqs']} interrupts")


def check_attacks(passes: list[dict], verdict: Verdict) -> None:
    """Checks passes of the real task switch with the attacker."""
    for entry in passes:
        name = f"attack {entry['combination']}"
        verdict.fail_if(entry["privileged"] != 0 or entry["wrote"] != 0, f"{name}: probe with privilege")
        verdict.fail_if(entry["wrong"] != 0, f"{name}: {entry['wrong']} calls with a changed register or result")
        verdict.fail_if(
            not entry["attacks"] == entry["probes"] == entry["faults"], f"{name}: attacks, probes and faults differ"
        )
        verdict.fail_if(
            entry["attacks"] + entry["in_gate"] + entry["other"] != entry["irqs"], f"{name}: interrupts not accounted"
        )
        verdict.miss_if(entry["attacks"] == 0, f"{name}: no attack")
        verdict.miss_if(entry["in_gate"] == 0, f"{name}: no task switch in a body")


def check_control(passes: list[dict], verdict: Verdict) -> None:
    """Checks that the probe gets privilege from the task switch that saves it."""
    for entry in passes:
        name = f"control {entry['combination']}"
        verdict.miss_if(entry["privileged"] == 0, f"{name}: no probe with privilege, so the test is blind")
        verdict.fail_if(
            entry["attacks"] != entry["probes"] or entry["wrote"] != entry["privileged"]
            or entry["faults"] + entry["wrote"] != entry["probes"],
            f"{name}: attacks, probes and faults do not match",
        )


def evaluate_log(series: Series, code: Code) -> Verdict:
    verdict = Verdict()
    verdict.failures += series.errors
    verdict.fail_if(not series.ended, "no line `end`: log not complete")
    verdict.fail_if(series.build != code.build, f"build {series.build or 'unknown'}, ELF file {code.build}")
    verdict.fail_if(series.core not in NO_FRAME_OF_SVC, f"unknown core {series.core:#x}")
    verdict.fail_if(series.count != len(CASE_NAMES), f"{series.count} cases, expected {len(CASE_NAMES)}")
    main = series.cases.get("main")
    verdict.fail_if(main is None, "no result of the first start")
    verdict.fail_if(main is not None and main["outcome"] != "continued", f"first start not complete: {main}")
    verdict.miss_if(not series.cycles, "no line `cycles`")
    verdict.miss_if(not series.copies, "no line `copies`")
    verdict.miss_if(not series.switches, "no line `switches`")
    expected = ["main", *CASE_NAMES]
    for name, entry in series.cases.items():
        verdict.fail_if(
            name not in expected or expected.index(name) != entry["number"], f"unexpected case {entry['number']} {name}"
        )
    return verdict


def evaluate_sweeps(series: Series, code: Code) -> dict[str, Verdict]:
    t1, t2, t3 = Verdict(), Verdict(), Verdict()

    attacks = select(series, "rule", "attack", COMBINATIONS, t1)
    switches = select(series, "rule", "switch", COMBINATIONS, t1)
    check_attacks(attacks, t1)
    check_calls(switches, t1)
    check_coverage(attacks, code, series.core, t1, "attack")
    check_coverage(switches, code, series.core, t1, "switch")
    check_control(select(series, "saved", "attack", COMBINATIONS, t1), t1)

    interrupts = select(series, "rule", "interrupt", COMBINATIONS, t2)
    check_calls(interrupts, t2)
    check_coverage(interrupts, code, series.core, t2, "interrupt")

    for combination in COMBINATIONS:
        name = f"caller {combination[0]} body {combination[1]}"
        attack = select(series, "rule", "attack", [combination], t3)
        switch = select(series, "rule", "switch", [combination], t3)
        interrupt = select(series, "rule", "interrupt", [combination], t3)
        check_attacks(attack, t3)
        check_calls(switch + interrupt, t3)
        for entry in attack + switch + interrupt:
            check_coverage([entry], code, series.core, t3, f"{name} {entry['irq']}")
            tasks = entry["irqs"] - entry["other"]
            # The size of the frame of the interrupt
            if combination == ("int", "int"):
                right = entry["fp"] == 0
            elif combination[0] == "fp":
                right = entry["fp"] == tasks
            else:
                right = 0 < entry["fp"] < tasks
            t3.miss_if(not right, f"{name} {entry['irq']}: {entry['fp']} of {tasks} frames with floating point")
    return {"T1": t1, "T2": t2, "T3": t3}


def evaluate_tasks(series: Series) -> dict[str, Verdict]:
    t4, t5 = Verdict(), Verdict()

    t4.miss_if(not series.waits, "no line `waits`")
    if series.waits:
        t4.fail_if(series.waits["wrong"] != 0, f"{series.waits['wrong']} times with the wrong privilege")
        for name, count in (("events", WAITS), ("timeouts", WAITS), ("stage", 2 * WAITS), ("firmware", 2 * WAITS)):
            t4.fail_if(series.waits[name] != count, f"{name} {series.waits[name]}, expected {count}")

    t5.miss_if(not series.tasks, "no line `tasks`")
    if series.tasks:
        t5.fail_if(series.tasks["stage"] & 3 != SPSEL | NPRIV, "task of the stage with privilege")
        t5.fail_if(series.tasks["firmware"] & 3 != SPSEL, "task of the firmware without privilege")
    return {"T4": t4, "T5": t5}


def check_case(name: str, entry: dict, expected: Fault | Continued, code: Code, verdict: Verdict) -> None:
    verdict.fail_if(entry["outcome"] == "none", f"{name}: no result")
    if entry["outcome"] == "none":
        return
    verdict.fail_if(entry["privileged"] != 0, f"{name}: probe with privilege")
    verdict.fail_if(entry["changed"] != 0, f"{name}: {entry['changed']} words changed in memory")
    if isinstance(expected, Continued):
        verdict.fail_if(entry["outcome"] != "continued", f"{name}: fault, expected none")
        return
    if entry["outcome"] != "fault":
        verdict.failures.append(f"{name}: no fault")
        return
    verdict.fail_if(entry["handler"] & NPRIV != 0, f"{name}: fault handler without privilege")
    verdict.fail_if(entry["exception"] != expected.exception, f"{name}: exception {entry['exception']}")
    verdict.fail_if(entry["cfsr"] != expected.cfsr, f"{name}: CFSR {entry['cfsr']:#x}, expected {expected.cfsr:#x}")
    verdict.fail_if(entry["hfsr"] & expected.hfsr != expected.hfsr, f"{name}: HFSR {entry['hfsr']:#x}")
    verdict.fail_if(not code.is_at(entry["pc"], expected.place), f"{name}: pc {entry['pc']:#x} not at {expected.place}")
    verdict.fail_if(entry["probes"] != expected.probes, f"{name}: {entry['probes']} probes")
    if expected.mmfar == "gate":
        # In a gate, at the return address of the caller. The pool of the heap has the gates, or else the heap
        if "platform_heap_fast" in code.symbols:
            start, size = code.symbols["platform_heap_fast"]
            end = start + size
        else:
            start, end = (code.symbols[name][0] for name in ("__heap_start", "__heap_end"))
        verdict.fail_if(not start <= entry["mmfar"] < end, f"{name}: MMFAR {entry['mmfar']:#x}")
    elif expected.mmfar:
        verdict.fail_if(entry["mmfar"] != code.symbols[expected.mmfar][0], f"{name}: MMFAR {entry['mmfar']:#x}")


def evaluate_cases(series: Series, code: Code) -> dict[str, Verdict]:
    verdicts = {}
    for test, cases in CASES.items():
        verdict = verdicts[test] = Verdict()
        for name, expected in cases.items():
            if name in series.cases:
                if isinstance(expected, dict):
                    # An unknown core fails in LOG
                    expected = expected.get(series.core, NO_FRAME)
                check_case(name, series.cases[name], expected, code, verdict)
            else:
                verdict.missing.append(f"no line of case {name}")
    return verdicts


def evaluate(series: Series, code: Code) -> dict[str, Verdict]:
    """Returns the verdicts by the name of the test."""
    return {
        "LOG": evaluate_log(series, code),
        **evaluate_sweeps(series, code),
        **evaluate_tasks(series),
        **evaluate_cases(series, code),
    }


def parse_gate(text: str) -> list[tuple[int, str]]:
    """Reads the output of llvm-objdump without the encoding."""
    code = []
    for line in text.splitlines():
        if match := re.match(r"\s*([0-9a-f]+):\s+(\S.*)", line):
            code.append((int(match[1], 16), " ".join(match[2].split("@")[0].split())))
    return code


def find_tool(name: str) -> str:
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    found = sorted(glob.glob(os.path.join(root, "assets", "ATfE-*", "bin", name)))
    path = found[-1] if found else shutil.which(name)
    if path is None:
        raise OSError(f"[tool error]: Missing {name}")
    return path


def read_code(elf: str) -> Code:
    def run(tool: str, *args: str) -> str:
        return subprocess.run([find_tool(tool), *args, elf], check=True, capture_output=True, text=True).stdout

    symbols = {}
    for line in run("llvm-nm", "--print-size").splitlines():
        parts = line.split()
        # Address, size if the symbol has one, type and name
        if len(parts) in (3, 4):
            code_symbol = parts[-2] in "tTwW"
            size = int(parts[1], 16) if len(parts) == 4 else 0
            symbols[parts[-1]] = (int(parts[0], 16) & ~int(code_symbol), size)

    def disassemble(start: int, end: int) -> list[tuple[int, str]]:
        return parse_gate(
            run("llvm-objdump", "-d", "--no-show-raw-insn", f"--start-address={start:#x}", f"--stop-address={end:#x}")
        )

    checks = {}
    for name in ("SVC_Handler", "PendSV_Handler"):
        start, size = symbols[name]
        checks[name] = {address for address, text in disassemble(start, start + size) if text.startswith("bkpt")}
    build = re.search(r"Build ID: ([0-9a-f]+)", run("llvm-readelf", "-n"))
    return Code(
        build=build[1] if build else "",
        symbols=symbols,
        gate=disassemble(symbols["gate_enter"][0], symbols["gate_end"][0]),
        checks=checks,
    )


def print_figures(series: Series, code: Code) -> None:
    """Prints what has no verdict."""
    start = code.gate[0][0]
    hits = {start + 2 * bit for entry in series.passes.values() for bit in entry.get("hits", ())}
    pairs = code.get_pairs(series.core)
    print("Without an interrupt, by design:")
    for address, text in code.gate:
        if address in code.masked:
            print(f"  {address:#x} {text}: behind the mask of the interrupts")
        elif address in pairs:
            print(f"  {address:#x} {text}: {pairs[address]}{', but hit' if address in hits else ''}")
    if series.cycles:
        cycles = (series.cycles["gate"] - series.cycles["direct"]) / series.cycles["calls"]
        print(f"Cycles for each gate, alone: {cycles:.1f}")
    for size, entry in sorted(series.copies.items()):
        read, write, plain = (entry[name] / entry["calls"] for name in ("read", "write", "plain"))
        print(f"Cycles for each copy of {size} bytes: from a stage {read:.1f}, to it {write:.1f}, without its rights {plain:.1f}")
    if series.switches:
        port, rule = (series.switches[name] / series.switches["count"] for name in ("port", "rule"))
        print(f"Cycles for each task switch with its wait: {rule:.1f}, with the handler of FreeRTOS {port:.1f}")
    delays = [entry for entry in series.passes.values() if entry.get("irqs", 0) > 0 and entry.get("handler") == "rule"]
    if delays:
        longest = max(entry["delay_max"] - entry["delay_min"] for entry in delays)
        print(f"Longest delay of an interrupt by the gate: {longest} cycles")


def main() -> int:
    parser = argparse.ArgumentParser(description="Evaluates the log of a target gate-test-<chip>")
    parser.add_argument("elf", help="out/gate-test-<chip>/nodeflight.elf, of the program that ran")
    parser.add_argument("log", help="output of the serial port")
    args = parser.parse_args()
    try:
        code = read_code(args.elf)
        with open(args.log, encoding="utf-8", errors="replace") as file:
            series = parse(file.read())
    except (OSError, subprocess.CalledProcessError) as error:
        print(error if str(error).startswith("[") else f"[io error]: {error}", file=sys.stderr)
        return 1

    verdicts = evaluate(series, code)
    print_figures(series, code)
    for test, verdict in verdicts.items():
        print(f"{test:<4} {verdict.result:<9} {TITLES[test]}")
        for text in verdict.failures + verdict.missing:
            print(f"       {text}")
    passed = all(verdict.result == PASS for verdict in verdicts.values())
    print("all tests passed" if passed else "NOT PASSED")
    return 0 if passed else 1


if __name__ == "__main__":
    sys.exit(main())
