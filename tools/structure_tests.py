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
Tests of the structure of the source: which files include and build what, the
priorities of the tasks, and the descriptions of the modules. Each rule is a
function that returns its findings. A test runs it on the repository, which has
none, and on examples that break it, each of which has one.

Run from the root of the repository, after ./configure.sh, with:
    python3 -I tools/structure_tests.py
"""

import os
import re
import sys
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "builddef", "lib"))
from kdl import parse_kdl  # noqa: E402

INCLUDE = re.compile(r'^[ \t]*#[ \t]*include[ \t]+[<"]([^>"]+)[>"]', re.MULTILINE)
CONDITION = re.compile(r"^[ \t]*#[ \t]*(?:if|ifdef|ifndef|elif)\b(.*)$", re.MULTILINE)
COMMENT = re.compile(r"/\*.*?\*/|//[^\n]*", re.DOTALL)

# Headers of the C library, the kernel and the vendored printf. Each other header of a node is in src/
LIBRARIES = {
    "errno.h", "float.h", "inttypes.h", "limits.h", "math.h", "stdarg.h", "stdatomic.h", "stdbool.h", "stddef.h",
    "stdint.h", "stdio.h", "stdlib.h", "string.h", "FreeRTOS.h", "queue.h", "semphr.h", "task.h", "tinyprintf.h",
}
# Selects the instructions of the processor core for the atomic types, and includes the kernel
CORE_HEADER = "src/integration/rtos.h"
# Names that differ between chips, their families or the computer
CHIP_NAME = re.compile(r"STM32|NRF|RP2|PICO|NF_TARGET|__arm__|__ARM_|__CORTEX|__linux|__x86|__unix|CFG_TUSB_MCU", re.I)

INTERFACES = "src/core/interface_types.h"
PERIPHERALS = "src/core/peripheral.h"
PRIORITIES = "src/integration/sys_allocation.h"
FUNDAMENTALS = "design/fundamentals/requirements.md"


def read_tree(directory, suffixes):
    """Returns {path from the root: text} of the files below a directory, without those of tests."""
    files = {}
    for base, dirs, names in os.walk(os.path.join(ROOT, directory)):
        dirs[:] = [name for name in dirs if name not in ("test", "gate_test")]
        for name in names:
            if name.endswith(suffixes):
                path = os.path.join(base, name)
                with open(path, encoding="utf-8") as file:
                    files[os.path.relpath(path, ROOT)] = file.read()
    return files


def chip_headers(files, start):
    """Returns the headers that a file reaches and that are neither common code nor a library, as findings."""
    found, seen, todo = [], set(), [start]
    while todo:
        path = todo.pop()
        if path in seen:
            continue
        seen.add(path)
        for name in INCLUDE.findall(files[path]):
            header = "src/" + name
            if header in files and not header.startswith("src/target/"):
                if header != CORE_HEADER:
                    todo.append(header)
            # The header of a module description is generated from it
            elif name not in LIBRARIES and not (
                    name.endswith("_md.h") and header.removesuffix("_md.h") + ".nfmod" in files):
                found.append(f"{start}: {path} includes {name}")
    return found


def chip_conditions(files, path):
    """Returns the conditions of the preprocessor in a file that depend on a chip, as findings."""
    return [f"{path}: condition{text}"
            for text in CONDITION.findall(COMMENT.sub("", files[path])) if CHIP_NAME.search(text)]


def device_findings(files):
    """A node for a device uses a peripheral only through its interface."""
    nodes = sorted(path for path in files if path.startswith("src/common/") and path.endswith((".c", ".h")))
    return [text for path in nodes for text in chip_headers(files, path) + chip_conditions(files, path)]


def interface_findings(files):
    """One definition of each type of interface, for each type of peripheral, without a chip in it."""
    found = [text for path in (INTERFACES, PERIPHERALS, "src/core/interface.h")
             for text in chip_headers(files, path) + chip_conditions(files, path)]
    listed = re.search(r"enum pp_type_s \{(.*?)\}", COMMENT.sub("", files[PERIPHERALS]), re.DOTALL)[1]
    types = [name.lower() for name in re.findall(r"\bPP_(\w+)", listed) if name != "NONE"]
    defined = {}
    for path, text in files.items():
        for name in re.findall(r"^(?:typedef )?struct (if_\w+_s) \{", COMMENT.sub("", text), re.MULTILINE):
            defined.setdefault(name, []).append(path)
    for name in types:
        for struct in (f"if_{name}_s", f"if_{name}_cf_s"):
            if defined.get(struct) != [INTERFACES]:
                found.append(f"{struct}: defined in {defined.get(struct, [])}")
    return found


TASK_CALL = re.compile(r"\b(xTaskCreate\w*|vTaskPrioritySet|rtos_task_create_\w+)\s*\(")
# The bands of nffwplt-sch-6, highest first. Between two of them the task that feeds the watchdog: a loop in a receiver
# has to stop it, and a long host access must not
BANDS = ("sensor", "schedule", "receiver", "watchdog", "host", "load")
TASKS = {
    "MD_MPU6X00": "sensor",
    "SC": "schedule",
    "MD_FPORT": "receiver", "MD_CRSF": "receiver",
    "TASK_WATCHDOG": "watchdog",
    "TASK_USB": "host", "TASK_LOG": "host", "TASK_FAULT_MONITOR": "host",
    "MD_NFCP": "host", "MD_MONITOR": "host", "MD_RECORDER": "host", "MD_SDCARD": "host",
    "TASK_MAIN": "load",
    # Takes the place of the interrupts in a simulation, and runs while all others wait
    "TASK_SIM": None,
}


def task_priorities(text):
    """Returns {task: (lowest, highest priority)}, with the schedules as SC."""
    macros = dict(re.findall(r"^#define SYS_ALLOCATION_(\w+)[ \t]+(.+?)[ \t]*$", COMMENT.sub("", text), re.MULTILINE))

    def value(term):
        term = term.strip(" ()")
        if "+" in term:
            return sum(value(part) for part in term.split("+"))
        return int(term) if term.isdigit() else value(macros[term.removeprefix("SYS_ALLOCATION_")])

    tasks = {}
    for name, entry in macros.items():
        if name.startswith(("TASK_", "MD_")):
            priority = value(entry.split(",")[2])
            tasks[name] = (priority, priority)
    base = value(macros["SC_PRIORITY_BASE"])
    tasks["SC"] = (base, base + value(macros["SC_PRIORITY_COUNT"]) - 1)
    return tasks


def priority_findings(files):
    """Each task has its priority from the table, and the table has the order of the bands."""
    tasks = task_priorities(files[PRIORITIES])
    found = [f"{name}: no band" for name in sorted(tasks.keys() - TASKS.keys())]
    found += [f"{name}: no task" for name in sorted(TASKS.keys() - tasks.keys())]
    for above, below in zip(BANDS, BANDS[1:]):
        for high in tasks:
            for low in tasks:
                if (TASKS.get(high), TASKS.get(low)) == (above, below) and tasks[high][0] <= tasks[low][1]:
                    found.append(f"{high}: not above {low}")
    # The macros of rtos.h take the priority from the table
    for path, text in files.items():
        if not path.startswith("src/integration/rtos."):
            for call in TASK_CALL.findall(COMMENT.sub("", text)):
                found.append(f"{path}: {call}")
            if not path.startswith("src/target/driver_test/") and "rtos_priority_raise" in COMMENT.sub("", text):
                found.append(f"{path}: rtos_priority_raise")
    return found


def built_sources(text):
    """Returns {target: source files of its program} from build.ninja."""
    sources = {}
    for target, source in re.findall(r"^build build/(\w+)/\S+\.o: \S+ (\S+\.c)\b", text, re.MULTILINE):
        source = source.removeprefix(f"build/{target}/nodeflight/")
        sources.setdefault(target, set()).add(source)
    return sources


# The clock, which a simulation replaces, and USB, which a computer does not have
NOT_ON_A_COMPUTER = ("src/core/model_time.c", "src/management/usb/")
SHARED = ("src/core/", "src/lib/", "src/integration/", "src/fundamentals/", "src/common/", "src/management/")
# Files that differ in the use of the processor only, for the atomic types and for the addresses of memory
PROCESSOR = ("src/integration/rtos.h", "src/management/usb/")


def native_findings(sources, files):
    """The native program has every shared file of each firmware, and no shared file depends on the target."""
    native = sources["native"]
    chips = {target: paths for target, paths in sources.items() if target not in ("native", "test", "fault")}
    found = [] if chips else ["no firmware"]
    for target, paths in sorted(chips.items()):
        shared = {path for path in paths if path.startswith(SHARED) and not path.startswith(NOT_ON_A_COMPUTER)}
        found += [f"{target}: {path} is not in the native program" for path in sorted(shared - native)]
        if not shared:
            found.append(f"{target}: no shared file")
    for path in sorted(files):
        if path.startswith(SHARED) and path.endswith((".c", ".h")) and not path.startswith(PROCESSOR):
            found += chip_conditions(files, path)
    return found


MONITOR = "src/fundamentals/heartbeat/heartbeat_monitor"
# Each function with what it may call. The load registers the monitor, and a run only reads the heartbeat
MONITOR_CALLS = {
    "heartbeat_monitor_sched_init": set(),
    "heartbeat_monitor_sched_run": {"heartbeat_is_younger"},
    "heartbeat_monitor_init": {"cf_error", "lk_register", "lk_request", "sc_register_client"},
}


def monitor_findings(files):
    """The monitor of a heartbeat has one output, and a run of it writes only that and calls nothing with an effect."""
    text = COMMENT.sub("", files[MONITOR + ".c"])
    functions = dict(re.findall(r"^\w[^\n;]*\b(\w+)\(\n[^;{}]*\)\n\{\n(.*?)^\}", text, re.MULTILINE | re.DOTALL))
    found = [f"{MONITOR}.c: function {name}" for name in sorted(functions.keys() ^ MONITOR_CALLS.keys())]
    for name, body in functions.items():
        calls = set(re.findall(r"(\w+)\s*\(", body)) - {"if", "sizeof", "return"}
        found += [f"{MONITOR}.c: {name} calls {call}" for call in sorted(calls - MONITOR_CALLS.get(name, set()))]
    run = functions.get("heartbeat_monitor_sched_run", "")
    targets = re.findall(r"([^\s;{}][^;{}=]*?)\s*(?:[-+*/%&|^]|<<|>>)?=(?!=)", run) + re.findall(r"\+\+|--", run)
    found += [f"{MONITOR}.c: a run writes {target}" for target in targets
              if target not in ("heartbeat_monitor_t *mon", "mon->healthy")]
    module = described_modules(files, MONITOR)["heartbeat_monitor"]
    outputs = [child.args[0] for child in module.children if child.name == "output"]
    return found + [f"{MONITOR}.nfmod: output {name}" for name in outputs if name != "healthy"]


# An integer without a stated size, but not a pointer to a function that returns one
PLAIN_INTEGER = re.compile(r"(?:(?:const|volatile|signed|unsigned)\s+)*(?:int|long|short|unsigned)\b[^(?]*")
BIT_FIELD = re.compile(r"[^?]*:\s*\w+")
PACKED_OR_DOUBLE = re.compile(r"\b(?:double|__packed|__attribute__\s*\(\([^;{]*packed\w*)\b")
# The functions of math.h that round, and those that are exact but no function here needs
MATHS = re.compile(r"\b(?:a?(?:sin|cos|tan)h?|atan2|exp[2m]?1?|pow|log(?:2|10|1p|b)?|hypot|cbrt|sqrt|fabs|fmod|remainder|"
                   r"ceil|floor|l?l?round|trunc|l?l?rint|nearbyint|fma|fmin|fmax|fdim|erfc?|[lt]gamma|ldexp|frexp|modf)"
                   r"[fl]?\s*\(")
EXACT = {"sqrtf", "fabsf", "fmodf", "ceilf"}
# The libraries of the chips and of the computer approximate these differently: one use of each
APPROXIMATED = {"sinf": "src/fundamentals/math/trigonometry.c", "tanf": "src/fundamentals/filter/filter_coef.c"}


def structure_fields(text):
    """Returns the declarations in the structures and unions of a text, those of inner ones more than once."""
    fields = []
    for match in re.finditer(r"\b(?:struct|union)\b[^;{}()=]*\{", text):
        end, depth = match.end(), 1
        while depth:
            depth += {"{": 1, "}": -1}.get(text[end], 0)
            end += 1
        fields += [" ".join(field.split()) for field in re.split(r"[;{}]", text[match.end():end - 1])]
    return fields


def result_findings(files):
    """Shared code has the same sizes and the same rounding on each target (docs/implementation/shared_code.md)."""
    found = []
    for path in sorted(files):
        if path.startswith(SHARED) and path.endswith((".c", ".h")):
            text = COMMENT.sub("", files[path])
            found += [f"{path}: field {field}" for field in structure_fields(text)
                      if PLAIN_INTEGER.fullmatch(field) or BIT_FIELD.fullmatch(field)]
            found += [f"{path}: {name}" for name in PACKED_OR_DOUBLE.findall(text)]
            found += [f"{path}: function {name}" for name in (call.rstrip("( \t\n") for call in MATHS.findall(text))
                      if name not in EXACT and APPROXIMATED.get(name) != path]
    return found


# The nodes of control logic, and what loads, connects and runs them
CONTROL = ("src/fundamentals/", "src/core/", "src/lib/")
VENDORS = {"stm32": "ST", "nrf": "Nordic", "rp2": "Raspberry Pi"}


def board_findings(sources, files):
    """The firmware of each chip has the same shared files, and those of control logic do not depend on the chip."""
    shared, vendors = {}, set()
    for target, paths in sorted(sources.items()):
        vendor = next((VENDORS[start] for start in VENDORS if target.startswith(start)), None)
        if vendor:
            vendors.add(vendor)
            shared[target] = {path for path in paths if path.startswith(SHARED)}
    found = [] if len(vendors) > 1 else ["fewer than two vendors"]
    every = set().union(*shared.values())
    found += [f"{target}: {path} is missing" for target, paths in shared.items() for path in sorted(every - paths)]
    for path in sorted(files):
        if path.startswith(CONTROL) and path.endswith((".c", ".h")):
            found += chip_conditions(files, path)
            # The core uses the clock and the file system, which are the same for each chip or stand behind an interface
            if not path.startswith("src/core/"):
                found += chip_headers(files, path)
    for name, node in sorted(described_modules(files, "src/fundamentals/").items()):
        found += [f"{name}: {child.args[0]} is a peripheral" for child in node.children
                  if child.name == "arg" and child.props.get("kind") not in ("scheduler", "link", "const")]
    return found


# The modules of each function in the table of general nodes. {} is a function that several filters share
FILTER = ("{}_f", "{}_coef_f", "{}_apply_f")
FUNCTIONS = {
    "Arithmetic": {"Add": ["add_f"], "subtract": ["sub_f"], "multiply": ["mul_f"], "divide": ["div_f"],
                   "negate": ["neg_f"], "sine": ["sin_f"]},
    "Limits": {"Minimum": ["min_f"], "maximum": ["max_f"], "clamp": ["clamp_f"], "map to another range": ["map_f"]},
    "Logic": {"Comparison with hysteresis": ["threshold_f"], "and": ["and_b"], "or": ["or_b"], "not": ["not_b"]},
    "Choice and memory": {"Select": ["select_f"], "hold": ["hold_f", "hold_b", "hold_i"]},
    "Time": {"Integral (free, limited, wrapped)": ["int_f", "int_limit_f", "int_wrap_f"], "derivative": ["der_f"],
             "time between runs": ["time_diff_f"]},
    "Filters": {
        "Low-pass of first and second order": [name.format(kind)
                                               for kind in ("lowpass", "lowpass2") for name in FILTER],
        "high-pass": [name.format("highpass") for name in FILTER],
        "notch": [name.format("notch") for name in FILTER],
        "band-pass": [name.format("bandpass") for name in FILTER],
        "each with a fixed or a moving frequency": [],
    },
}


def described_modules(files, directory="src/"):
    """Returns {module: its node of the description}."""
    return {node.args[0]: node
            for path, text in files.items() if path.startswith(directory) and path.endswith(".nfmod")
            for node in parse_kdl(path, text) if node.name == "module"}


def function_findings(files, design):
    """Each function in the table of general nodes has its modules in Fundamentals."""
    table = design.split("The table lists the general nodes of `calc-1`")[1].split("\n\n")[1]
    rows = [[cell.strip() for cell in line.strip("|").split("|")] for line in table.splitlines()[2:]]
    listed = {group: re.split(r", (?![^(]*\))", functions) for group, functions in rows}
    modules = described_modules(files, "src/fundamentals/")
    found = [f"{group}: {name} has no module here" for group, names in listed.items() for name in names
             if name not in FUNCTIONS.get(group, {})]
    found += [f"{group}: {name} is not in the table" for group, names in FUNCTIONS.items() for name in names
              if name not in listed.get(group, [])]
    return found + [f"{name}: missing module {module}" for names in FUNCTIONS.values() for name, needed in names.items()
                    for module in needed if module not in modules]


def permit_findings(files):
    """Each module with a permit as output, except the gate, is described as dangerous, with a warning."""
    found = []
    for name, node in sorted(described_modules(files).items()):
        gives = any(child.name == "output" and child.props.get("type") == "arming" for child in node.children)
        if gives and name != "arming_gate":
            marks = {child.name: child.args[0] for child in node.children if child.name in ("class", "warning")}
            if marks.get("class") != "dangerous" or not marks.get("warning"):
                found.append(f"{name}: not marked as dangerous")
    return found


# The link types of a single value, with their types in C. A processor core writes and reads each in one instruction:
# none is larger than a word, and outside of a packed structure the compiler aligns it
SINGLE_VALUES = {"FLOAT": "float", "BOOL": "bool", "INT": "int32_t"}
# Several words: a permit and a heartbeat detect a mix themselves, and for a vector it is a known limit
LINK_TYPES = {**SINGLE_VALUES, "ARMING": "arming_permit_t", "HEARTBEAT": "heartbeat_t", "FLOAT_VECTOR": "float"}
NOT_A_LINK_TYPE = {"NULL", "FLOAT_VECTOR_BASE", "FLOAT_VECTOR_LAST"}
SAMPLE, PARAM = "src/lib/sample.h", "src/core/param.h"
LINK_CALL = re.compile(r"\blk_(register|request)\(([^;{}]*?)\)\s*(?:;|<|\{|&&|\|\|)")
DECLARATION = re.compile(r"(?:const |static )*(\w+) (\**)(\w+)(?:\[[^]]*\])*")
AGGREGATE = re.compile(r"\s*(?:struct|union)\s*\{")


def parse_members(text, start):
    """Returns {member: type} of the structure whose members start at a position, and the position of its end. A type is
    a name without const, such as `float *`, or the members of an inner structure."""
    members = {}
    while not re.match(r"\s*\}", text[start:]):
        inner = AGGREGATE.match(text, start)
        if inner:
            kind, start = parse_members(text, inner.end())
        end = text.index(";", start)
        field = " ".join(text[start:end].split())
        declared = DECLARATION.fullmatch(field)
        if inner:
            members[field.strip("} ")] = kind
        elif declared:
            members[declared[3]] = f"{declared[1]} {declared[2]}".strip()
        start = end + 1
    return members, text.index("}", start)


def member_types(kind):
    """Returns the names of the types in a type, which are several in a union."""
    return set().union(*map(member_types, kind.values())) if isinstance(kind, dict) else {kind}


def target_types(structures, before, target):
    """Returns the types of the memory that a call names, such as `&x->in[0]`. `before` is the text up to the call."""
    variable, *members = re.sub(r"\(.*?\)|\[.*?\]|[&\s]", "", target).replace("->", ".").split(".")
    declared = re.findall(rf"\b(\w+) \*{variable}\b", before)
    kind = declared[-1] if declared else "unknown"
    for member in members:
        fields = kind if isinstance(kind, dict) else structures.get(kind, {})
        kind = fields.get(member, "unknown")
    return member_types(kind)


def link_findings(files):
    """A link to a single value has a type that one instruction writes and reads, at its source and at its reader."""
    texts = {path: COMMENT.sub("", text) for path, text in files.items() if path.endswith((".c", ".h"))}
    structures = {match[1] + "_t": parse_members(text, match.end())[0] for text in texts.values()
                  for match in re.finditer(r"\b(?:struct|union) (\w+)_[su] \{", text)}
    listed = re.search(r"enum lk_type_s \{(.*?)\}", texts[SAMPLE], re.DOTALL)[1]
    found = [f"{SAMPLE}: link type {name}" for name in re.findall(r"\bLK_TYPE_(\w+)", listed)
             if name not in LINK_TYPES and name not in NOT_A_LINK_TYPE]
    # A link reads a parameter in the same way
    found += [f"{PARAM}: value of type {kind}"
              for kind in sorted(member_types(structures["param_value_t"]) - set(SINGLE_VALUES.values()))]
    for path, text in sorted(texts.items()):
        calls = [] if path.startswith("src/core/link.") else list(LINK_CALL.finditer(text))
        if calls and re.search(r"\b_*packed", text):
            found.append(f"{path}: packed")
        for call in calls:
            words = [" ".join(word.split()) for word in re.split(r",(?![^()]*\))", call[2])]
            allowed = set(LINK_TYPES.values())
            if call[1] == "request":
                kind = re.match(r"LK_TYPE_([A-Z_]+)", words[1])
                if not kind:
                    # A function for several types, whose callers name the type
                    continue
                allowed = {f"{LINK_TYPES.get(kind[1])} *"}
            found += [f"{path}: {call[1]} {target.split(' ')[-1]} of type {name}" for target in words[2:]
                      for name in sorted(target_types(structures, text[:call.start()], target) - allowed)]
    return found


NODES = ("src/fundamentals/", "src/common/", "src/management/")
# Each function that gives the time of the kernel, not those that only wait
KERNEL_CLOCK = re.compile(r"\b(?:rtos_tick_count|rtos_time_us|systime_\w+|xTaskGetTickCount\w*)\b")
# The functions that use it, none for a calculation of a node
KERNEL_CLOCK_USES = {
    # The wait for a frame
    "src/common/receiver/crsf.c": {"crsf_set_losses", "crsf_task"},
    "src/common/receiver/fport.c": {"fport_task"},
    # The wait for the card, and for the next try
    "src/common/sdcard/sdcard.c": {"sdcard_deadline", "sdcard_expired", "sdcard_initialize"},
    # The wait for the rest of a packet, and the end of a session
    "src/management/nfcp/nfcp.c": {"nfcp_rx_packet", "nfcp_task", "nfcp_refresh_session"},
    # The time since the start, for the operator
    "src/management/nfcp/nfcp_cls_state.c": {"nfcp_cls_state_health"},
    # The time of a fault in the report, for the operator
    "src/management/record/fault_report.c": {"fault_report_write_fault"},
    # The wait for the next sync, and the longest write in the log, for the operator
    "src/management/record/recorder.c": {"recorder_sync_left", "recorder_write", "recorder_record"},
}


def clock_findings(files):
    """A node, and a library or an input of the simulation that it uses, takes its time from the model time. Each
    exception is in use."""
    found, used = [], set()
    for path, text in sorted(files.items()):
        if path.startswith((*NODES, "src/lib/", "src/simulation/")) and path.endswith((".c", ".h")):
            text = COMMENT.sub("", text)
            for clock in KERNEL_CLOCK.finditer(text):
                # The name of a function ends the first line of its definition, and a macro is none
                line = re.findall(r"^(?:\w.*?\b(\w+)\($|#[ \t]*define\b)", text[:clock.start()], re.MULTILINE)
                name = line[-1] if line else ""
                if name in KERNEL_CLOCK_USES.get(path, ()):
                    used.add((path, name))
                else:
                    found.append(f"{path}: {clock[0]} in {name or 'no function'}")
    return found + [f"{path}: no clock in {name}" for path, names in KERNEL_CLOCK_USES.items() for name in sorted(names)
                    if (path, name) not in used]


FUNCTION_TYPE = re.compile(r"\btypedef\b[^;{}()]*?(?:\(\s*\*\s*(\w+)\s*\)|\b(\w+)(?=\s*\((?!\s*\*)))\s*\(")
# A handler of an interrupt, or a register of the interrupts
INTERRUPT = re.compile(r"\b(?:\w+_IRQHandler|NVIC_\w+|irq_\w+(?=\())")
CALL = re.compile(r"(\w+)\s*\(")


def interrupt_findings(files):
    """The code of a chip, which has the interrupts, neither includes a node nor gets a function of one. The handler
    for a fault is an exception, if it only stops an output."""
    texts = {path: COMMENT.sub("", text) for path, text in files.items() if path.endswith((".c", ".h"))}
    found = []
    for start in sorted(texts):
        if start.startswith("src/target/") and not start.startswith("src/target/driver_test/"):
            seen, todo = {start}, [start]
            while todo:
                path = todo.pop()
                for header in ("src/" + name for name in INCLUDE.findall(texts[path])):
                    if header.startswith(NODES):
                        found.append(f"{start}: {path} includes {header}")
                    elif header in texts and header not in seen:
                        seen.add(header)
                        todo.append(header)
    # A driver gets what a node gives it through its interface: no pointer to a function in a configuration or argument
    interface = texts[INTERFACES]
    types = {name for text in texts.values() for names in FUNCTION_TYPE.findall(text) for name in names if name}
    found += [f"{INTERFACES}: function type {name}" for name in sorted(types & set(re.findall(r"\w+", interface)))]
    for name, start in ((match[1], match.end()) for match in re.finditer(r"\bstruct (\w+) \{", interface)):
        body = interface[start:re.compile(r"^\}", re.MULTILINE).search(interface, start).start()]
        for field in body.split(";"):
            # The functions of the interface itself belong to the driver
            own = not name.endswith("_cf_s") and re.match(r"[^(]*(?:\(\([^)]*\)\)[^(]*)?\(\*\w+\)", field)
            found += [f"{INTERFACES}: function {pointer} in {name}"
                      for pointer in re.findall(r"\(\s*\*\s*(\w+)\s*\)\s*\(", field[own.end() if own else 0:])]
    for path, text in sorted(texts.items()):
        if path.startswith(NODES):
            found += [f"{path}: {name}" for name in INTERRUPT.findall(text)]
            found += [f"{path}: includes {name}" for name in INCLUDE.findall(text) if name.startswith("target/")]
            for handler in re.findall(r"\bfault_register_handler\(\s*(\w+)", text):
                body = re.search(rf"^\w[^\n;]*\b{handler}\(\n[^;{{}}]*\)\n\{{\n(.*?)^\}}", text,
                                 re.MULTILINE | re.DOTALL)
                calls = set(CALL.findall(body[1])) if body else {"no function"}
                found += [f"{path}: {handler} calls {call}" for call in sorted(calls - {"hold_low"})]
    return found


ATTRIBUTE = re.compile(r"__attribute__\s*\(\(.*?\)\)")
DIRECTIVE = re.compile(r"^[ \t]*#(?:[^\n]*\\\n)*[^\n]*", re.MULTILINE)
# Memory that the caller does not give: of the allocators, and of functions that keep a state
OTHER_MEMORY = re.compile(r"\b(?:rtos_alloc\w*|pvPort\w+|[cm]alloc|realloc|free|strtok|s?rand)(?=\s*\()")


def writable_variables(text):
    """Returns the declarations of variables that outlive a call and are not constant."""
    text, outside, depth = DIRECTIVE.sub("", ATTRIBUTE.sub("", text)), "", 0
    for char in text:
        # A function or the values of a variable become {}, and the brace after a function ends its declaration
        depth -= char == "}"
        outside += char if depth == 0 else ""
        depth += char == "{"
    found = []
    for declaration in re.split(r";|(?<=\))\s*\{?\}", outside) + re.findall(r"[;{}]\s*(static\b[^;{]*)", text):
        name = " ".join(declaration.split("=")[0].split())
        # With a parenthesis, only a pointer to a function is a variable. A type alone is none
        variable = re.match(r"[^(]*\(\*", name) if "(" in name else re.search(r"\w \**\w+(?:\[[^]]*\])*$", name)
        if variable and not re.match(r"typedef\b|(?:struct|union|enum) \w+$", name) and not re.search(
                r"\bconst\b[^*]*$", name):
            found.append(name)
    return found


def library_findings(files):
    """A library keeps no data of its own, and takes no memory."""
    found = []
    for path, text in sorted(files.items()):
        if path.startswith("src/lib/") and path.endswith((".c", ".h")):
            text = COMMENT.sub("", text)
            found += [f"{path}: variable {name}" for name in sorted(set(writable_variables(text)))]
            found += [f"{path}: call of {name}" for name in OTHER_MEMORY.findall(text)]
    return found


DRIVER_TESTS = "src/target/driver_test/"
# With a directory for each board, for the image <board>-scenarios
SCENARIOS, SCENARIO_BASES = "scenarios/", "scenarios/base/"
# By the start of the directory of the image. Servos are wired to these pins of the board for the tests: a driver test on
# them moves the servos
WIRED_PINS = {"nucleo-f722ze": {"pin_a00", "pin_b00"}}


def wired_pin_findings(files):
    """No image of the driver tests sets up a pin that has a device on the board for the tests. The test cases of the
    scenarios run on all boards, so none of them sets up such a pin."""
    found = []
    for path, text in sorted(files.items()):
        for board, pins in WIRED_PINS.items():
            if path.startswith((DRIVER_TESTS + board, SCENARIO_BASES + board)) or path.endswith(".feature"):
                words = {word for line in text.splitlines() for word in line.partition("#")[0].split()}
                found += [f"{path}: {pin}" for pin in sorted(words & pins)]
    return found


# Test builds: the unit tests, and the simulator with faults. The driver tests are not among the targets of built_sources()
TEST_BUILDS = ("test", "fault")


def product_findings(sources):
    """No firmware of a target has a node of the driver tests."""
    return [f"{target}: {path}" for target, paths in sorted(sources.items()) if target not in TEST_BUILDS
            for path in sorted(paths) if path.startswith(DRIVER_TESTS)]


class StructureTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.files = read_tree("src", (".c", ".h", ".nfmod"))
        with open(os.path.join(ROOT, "build.ninja"), encoding="utf-8") as file:
            cls.sources = built_sources(file.read())
        with open(os.path.join(ROOT, FUNDAMENTALS), encoding="utf-8") as file:
            cls.design = file.read()

    def changed(self, path, old, new):
        """Returns the files with one change."""
        self.assertEqual(self.files[path].count(old), 1, (path, old))
        return {**self.files, path: self.files[path].replace(old, new)}

    def added(self, path, text):
        """Returns the files with a text at the end of one, which can be a new one."""
        return {**self.files, path: self.files.get(path, "") + text}

    def check(self, rule, good, *bad):
        """A rule has no finding in the repository, and one in each example, which names the given text."""
        self.assertEqual(rule(*good), [])
        for arguments, text in bad:
            with self.subTest(text):
                found = rule(*arguments)
                self.assertTrue(found and all(text in line for line in found), found)

    def test_products(self):
        self.assertIn("stm32f746xg", self.sources)
        more = {**self.sources, "native": self.sources["native"] | {DRIVER_TESTS + "test_fault.c"}}
        self.check(product_findings, [self.sources], ([more], "native: " + DRIVER_TESTS + "test_fault.c"))

    def test_wired_pins(self):
        files = read_tree(DRIVER_TESTS, (".nfnet",)) | read_tree(SCENARIOS, (".nfnet", ".feature"))
        paths = [start + "nucleo-f722ze/boot.nfnet" for start in (DRIVER_TESTS, SCENARIO_BASES)]
        self.check(wired_pin_findings, [files],
                   *(([{**files, path: files[path] + "per x gpio_a00 pin_a00\n"}], f"{path}: pin_a00")
                     for path in [*paths, SCENARIOS + "system/monitoring.feature"]))

    # @verifies nffwcom-dev-2@1
    def test_devices(self):
        self.assertIn("src/common/output/servo.c", self.files)
        servo = "src/common/output/servo.c"
        self.check(
            device_findings, [self.files],
            ([self.added(servo, '\n#include "stm32f7xx.h"\n')], "servo.c includes stm32f7xx.h"),
            ([self.added(servo, '\n#include "target/stm32f/peripheral/timer.h"\n')],
             "servo.c includes target/stm32f/peripheral/timer.h"),
            ([self.added(servo, "\n#ifdef STM32F7\n#endif\n")], "condition STM32F7"),
            # Through a header of common code
            ([self.added("src/core/module.h", '\n#include "nrf.h"\n')], "src/core/module.h includes nrf.h"),
        )

    # @verifies nffwplt-per-3@1
    def test_interfaces(self):
        driver = "src/target/nrf52/peripheral/spi.h"
        self.check(
            interface_findings, [self.files],
            ([self.added(INTERFACES, "\n#if defined(NRF52840_XXAA)\n#endif\n")], "condition defined(NRF52840_XXAA)"),
            ([self.added(INTERFACES, '\n#include "stm32f4xx.h"\n')], "includes stm32f4xx.h"),
            ([self.added(driver, "\nstruct if_spi_s {\n    int own;\n};\n")], "if_spi_s: defined in"),
            ([self.changed(PERIPHERALS, "    PP_GPIO,", "    PP_GPIO,\n    PP_ADC,")], "if_adc_"),
        )

    # @verifies nffwplt-sch-6@2
    def test_priorities(self):
        self.check(
            priority_findings, [self.files],
            ([self.changed(PRIORITIES, '"crsf", 256, 7', '"crsf", 256, 8')], "SC: not above MD_CRSF"),
            ([self.changed(PRIORITIES, '"recorder", 592, 3', '"recorder", 592, 7')], "not above MD_RECORDER"),
            ([self.changed(PRIORITIES, '"sys watchdog", 128, 5', '"sys watchdog", 128, 4')],
             "TASK_WATCHDOG: not above TASK_USB"),
            ([self.changed(PRIORITIES, '"sys log", 128, 2', '"sys log", 128, 1')], "TASK_LOG: not above TASK_MAIN"),
            ([self.changed(PRIORITIES, '"mpu6x00", 256, SYS_ALLOCATION_SENSOR_PRIORITY', '"mpu6x00", 256, 15')],
             "MD_MPU6X00: not above SC"),
            ([self.added(PRIORITIES, '\n#define SYS_ALLOCATION_MD_NEW "new", 256, 2\n')], "MD_NEW: no band"),
            ([self.added("src/core/log.c", "\nvoid f(void) { vTaskPrioritySet(NULL, 9); }\n")], "vTaskPrioritySet"),
            ([self.added("src/core/log.c", "\nvoid f(void) { rtos_priority_raise(); }\n")], "rtos_priority_raise"),
        )

    # @verifies nffwtgt-nat-1@1
    def test_native(self):
        scheduler = "src/core/scheduler.c"
        less = {**self.sources, "native": self.sources["native"] - {scheduler}}
        self.check(
            native_findings, [self.sources, self.files],
            ([less, self.files], "src/core/scheduler.c is not in the native program"),
            ([{"native": self.sources["native"]}, self.files], "no firmware"),
            ([self.sources, self.added(scheduler, "\n#ifndef __arm__\n#endif\n")], "scheduler.c: condition __arm__"),
        )

    # @verifies nffwfun-beat-4@1
    def test_monitor(self):
        source, run = MONITOR + ".c", "    mon->healthy = heartbeat_is_younger(mon->in, mon->max_age_ms);\n"
        self.check(
            monitor_findings, [self.files],
            ([self.changed(source, run, run + '    log_println("late");\n')], "sched_run calls log_println"),
            ([self.changed(source, run, run + "    mon->max_age_ms += 1;\n")], "a run writes mon->max_age_ms"),
            ([self.changed(source, run, run + "    *(uint32_t *) mon->in = 0;\n")],
             "a run writes *(uint32_t *) mon->in"),
            ([self.changed(source, run, run + "    mon->max_age_ms++;\n")], "a run writes ++"),
            ([self.added(source, "\nvoid f(\n    void)\n{\n}\n")], "function f"),
            ([self.changed(MONITOR + ".nfmod", "    output healthy type=bool {",
                           "    output age type=int\n    output healthy type=bool {")],
             "output age"),
        )

    def test_results(self):
        add, log = "src/fundamentals/math/arithmetic.c", "src/core/log.h"
        self.check(
            result_findings, [self.files],
            ([self.changed(log, "    uint16_t len;", "    int len;")], "log.h: field int len"),
            ([self.added(log, "\nunion u {\n    struct {\n        unsigned long all[2];\n    } in;\n};\n")],
             "log.h: field unsigned long all[2]"),
            ([self.added(log, "\nstruct b {\n    uint8_t low : 4;\n};\n")], "log.h: field uint8_t low : 4"),
            ([self.added(log, "\nstruct __attribute__((packed)) p {\n    uint8_t a;\n};\n")], "log.h: __attribute__((packed"),
            ([self.added(add, "\nfloat f(double x) { return x; }\n")], "arithmetic.c: double"),
            ([self.added(add, "\nfloat f(float x) { return expf(x); }\n")], "arithmetic.c: function expf"),
            ([self.added(add, "\nfloat f(float x) { return sinf (x); }\n")], "arithmetic.c: function sinf"),
        )

    # @verifies nffw-port-1@1
    # @verifies nffwfun-calc-2@2
    def test_boards(self):
        add, arithmetic = "src/fundamentals/math/arithmetic.c", "src/fundamentals/math/arithmetic.nfmod"
        less = {**self.sources, "nrf52840": self.sources["nrf52840"] - {add}}
        one = {target: paths for target, paths in self.sources.items() if target.startswith(("stm32", "native"))}
        self.check(
            board_findings, [self.sources, self.files],
            ([less, self.files], "nrf52840: src/fundamentals/math/arithmetic.c is missing"),
            ([one, self.files], "fewer than two vendors"),
            ([self.sources, self.added(add, "\n#ifdef NRF52840_XXAA\n#endif\n")], "arithmetic.c: condition"),
            ([self.sources, self.added(add, '\n#include "target/stm32f/chip.h"\n')], "arithmetic.c includes target"),
            ([self.sources, self.added(arithmetic, '\nmodule pin_f {\n    doc "A pin."\n'
                                                   '    arg pin kind=peripheral type=gpio\n}\n')],
             "pin_f: pin is a peripheral"),
        )

    # @verifies nffwplt-link-5@1
    def test_links(self):
        servo, monitor = "src/common/output/servo.c", "src/fundamentals/heartbeat/heartbeat_monitor.c"
        arithmetic, hold = "src/fundamentals/math/arithmetic.c", "src/fundamentals/math/logic.c"
        self.check(
            link_findings, [self.files],
            ([self.changed(SAMPLE, "    LK_TYPE_INT,", "    LK_TYPE_INT,\n    LK_TYPE_LONG,")], "link type LONG"),
            ([self.changed(PARAM, "    int32_t i;", "    int64_t i;")], "param.h: value of type int64_t"),
            # A source of two words, one of them in a union, and a reader of two words
            ([self.changed(monitor, "    bool healthy;", "    uint64_t healthy;")],
             "heartbeat_monitor.c: register &mon->healthy of type uint64_t"),
            ([self.changed(hold, "        int32_t i;", "        double i;")],
             "logic.c: register &h->out of type double"),
            ([self.changed(servo, "    const float *f_value;", "    const double *f_value;")],
             "servo.c: request &servo->f_value of type double *"),
            ([self.added(arithmetic, "\nstruct __attribute__((packed)) p_s {\n    float a;\n};\n")],
             "arithmetic.c: packed"),
        )

    # @verifies nffwplt-time-1@1
    def test_clock(self):
        timebase, crsf = "src/fundamentals/signal/timebase.c", "src/common/receiver/crsf.c"
        stamp, recorder = "src/lib/stamp.c", "src/management/record/recorder.c"
        use = "void f(\n    void)\n{\n    last = %s();\n}\n"
        self.check(
            clock_findings, [self.files],
            ([self.added(timebase, use % "rtos_tick_count")], "timebase.c: rtos_tick_count in f"),
            ([self.added(stamp, use % "systime_get_us")], "stamp.c: systime_get_us in f"),
            # Another function in a file with a wait
            ([self.added(crsf, use % "rtos_time_us")], "crsf.c: rtos_time_us in f"),
            ([self.added(crsf, "\n#define NOW xTaskGetTickCount()\n")], "crsf.c: xTaskGetTickCount in no function"),
            ([{**self.files, recorder: self.files[recorder].replace("recorder_sync_left(", "recorder_left(")}],
             "recorder"),
        )

    # @verifies nffwtgt-drv-5@3
    def test_interrupts(self):
        uart, servo = "src/target/stm32f/peripheral/uart.c", "src/common/output/servo.c"
        self.check(
            interrupt_findings, [self.files],
            ([self.added(uart, '\n#include "common/output/servo.h"\n')], "uart.c includes src/common/output/servo.h"),
            # Through a header of the target
            ([self.added("src/target/stm32f/peripheral/uart.h", '\n#include "fundamentals/math/integral.h"\n')],
             "uart.h includes src/fundamentals/math/integral.h"),
            ([self.changed(INTERFACES, "    uint32_t baudrate;",
                           "    uint32_t baudrate;\n    void (*done)(void *storage);")],
             "function done in if_serial_cf_s"),
            ([self.changed(INTERFACES, "    uint32_t baudrate;", "    uint32_t baudrate;\n    sc_clinet_run_t done;")],
             "function type sc_clinet_run_t"),
            ([self.changed(INTERFACES, "    void (*hold_low)(if_pwm_t *iface);",
                           "    void (*hold_low)(if_pwm_t *iface, void (*done)(void *storage));")],
             "function done in if_pwm_s"),
            ([self.added(servo, "\nvoid TIM2_IRQHandler(\n    void)\n{\n}\n")], "servo.c: TIM2_IRQHandler"),
            ([self.added(servo, '\n#include "target/stm32f/resource/dma.h"\n')], "servo.c: includes target"),
            # A handler for a fault that does more than stop an output
            ([self.changed(servo, "    pwm->hold_low(pwm);", "    pwm->hold_low(pwm);\n    log_println(\"stop\");")],
             "servo.c: servo_fault calls log_println"),
        )

    # @verifies nffwlib-fn-2@1
    def test_libraries(self):
        crc, nfrec = "src/lib/crc.c", "src/lib/nfrec.h"
        self.check(
            library_findings, [self.files],
            ([self.added(crc, "\nstatic uint16_t crc_last;\n")], "crc.c: variable static uint16_t crc_last"),
            ([self.added(crc, "\nuint8_t crc_work[64] = {0};\n")], "crc.c: variable uint8_t crc_work[64]"),
            # The pointer changes, not the text
            ([self.added(crc, '\nstatic const char *crc_name = "crc";\n')],
             "crc.c: variable static const char *crc_name"),
            ([self.added(crc, "\nstatic void (*crc_done)(void);\n")], "crc.c: variable static void (*crc_done)"),
            ([self.added(crc, "\nvoid crc_count(\n    void)\n{\n    static int count;\n\n    count++;\n}\n")],
             "crc.c: variable static int count"),
            ([self.added(nfrec, "\nextern uint32_t nfrec_files;\n")], "nfrec.h: variable extern uint32_t nfrec_files"),
            ([self.added(crc, "\nvoid *crc_new(\n    void)\n{\n    return malloc(4);\n}\n")], "crc.c: call of malloc"),
        )

    # @verifies nffwfun-calc-1@2
    def test_functions(self):
        less = {path: text for path, text in self.files.items() if not path.endswith("/trigonometry.nfmod")}
        row = "| Limits | Minimum, maximum,"
        self.assertEqual(self.design.count(row), 1)
        self.check(
            function_findings, [self.files, self.design],
            ([less, self.design], "sine: missing module sin_f"),
            ([self.files, self.design.replace(row, "| Limits | Minimum, maximum, modulo,")],
             "modulo has no module here"),
            ([self.files, self.design.replace(row, "| Limits | Minimum,")], "maximum is not in the table"),
        )

    # @verifies nffwfun-arm-5@1
    def test_permits(self):
        always = "src/fundamentals/arming/arming_always.nfmod"
        self.assertIn("arming_gate", described_modules(self.files))
        self.check(
            permit_findings, [self.files],
            ([self.changed(always, "    class dangerous\n", "")], "arming_always: not marked"),
            ([self.added("src/common/output/servo.nfmod",
                         '\nmodule own_permit {\n    doc "A permit."\n    output out type=arming\n}\n')],
             "own_permit: not marked"),
        )


if __name__ == "__main__":
    unittest.main()
