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

"""Generates the module and peripheral type declarations of the firmware from their descriptions.

The formats, the generated files and the checks are specified in
docs/module_description_format.md and docs/peripheral_descriptions.md. The
KDL files are parsed by ../kdl.py.

    moddesc.py generate --units <units.nfunits> --c <file>_md.c --h <file>_md.h <file>.nfmod
    moddesc.py peripheral --c <file>_md.c --h <file>_md.h --inc <dir>... <file>.nfperiph
    moddesc.py index --units <units.nfunits> --c module_index.c --h module_index.h
        --kdl <kdl>... --headers <_md.h>... [--symbols <file>.nfsym...]
    moddesc.py install --dir <dir> <kdl>...
    moddesc.py stamp <file>

`--units` gives the quantities that the quantity expressions of the module
descriptions name, src/core/units.nfunits. `generate` validates one module
description and writes its declarations.
`peripheral` does the same for a peripheral type description; `--inc` gives
the directories that headers are included relative to, one of which holds
`<file>.nfperiph`. `index` validates the module descriptions of a target and
writes the table of their modules, sorted by name; `--headers` gives the
`_md.h` of each `--kdl`, in the same order. `--symbols` gives the symbol
files, which it checks against the modules that name them. `install` copies the module
descriptions and units.nfunits to `<dir>`, and removes other files there. `stamp` creates an
empty file if it is missing.

Every command writes a file only when its content changes, so that ninja,
with `restat`, rebuilds only what depends on a changed file.
"""

from __future__ import annotations

import argparse
import math
import os
import re
import sys
from dataclasses import dataclass, field
from typing import Collection, Dict, List, NoReturn, Optional, Sequence, Set, Tuple, Union

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from kdl import KdlError, Node, parse_kdl  # noqa: E402

FORMAT_NAME = "nodeflight-modules"
# Version 2 adds the link types arming and heartbeat, the size and the list of a link, the unit of a value, the
# use of a peripheral, any_stage of a schedule, instance of a string, and class, warning, symbol and privileged of a module
FORMAT_VERSIONS = (1, 2)
PP_FORMAT_NAME = "nodeflight-peripherals"
PP_FORMAT_VERSIONS = (1,)
UNITS_FORMAT_NAME = "nodeflight-units"
UNITS_FORMAT_VERSIONS = (1,)
SYM_FORMAT_NAME = "nodeflight-symbols"
SYM_FORMAT_VERSIONS = (1,)

PERIPHERAL_TYPES = ("any", "gpio", "serial", "pwm", "spi")
# The interface types a peripheral type implements: every type but `any`
PP_INTERFACE_TYPES = PERIPHERAL_TYPES[1:]
# The resource kinds of the arguments of a peripheral type: the prefix of the
# resource names, pin_* and dma_*
RESOURCE_KINDS = ("pin", "dma")
# What the pins that share one edge interrupt have in common
EDGE_SHARED = ("member",)
SCHEDULER_DIRS = ("in", "out")
VALUE_TYPES = ("float", "bool", "int")
# The types of links and outputs, by the version of the file: a permit to arm and a heartbeat have no constant
VALUELESS_TYPES = ("arming", "heartbeat")
LINK_TYPES = {1: VALUE_TYPES, 2: VALUE_TYPES + VALUELESS_TYPES}
# The elements of a float vector, the size of a link or an output. The type byte of NFCP holds up to 127
VECTOR_SIZE_MIN = 2
VECTOR_SIZE_MAX = 16
SIZE_PROPS: Dict[int, Tuple[str, ...]] = {1: (), 2: ("size",)}
# The last argument of a module takes the remaining words of the line
LIST_PROPS: Dict[int, Tuple[str, ...]] = {1: (), 2: ("list",)}
# By the value of the property, the least number of words
LIST_MODES = ("list", "list_nonempty")
# The units in which host tools show a value of DISPLAY_QUANTITY; the firmware and all files keep rad/s
UNIT_PROPS: Dict[int, Tuple[str, ...]] = {1: (), 2: ("unit",)}
DISPLAY_QUANTITY = "angle/time"
# What a module asks of the hardware that a peripheral shares with others, by the type of the peripheral
USE_PROPS: Dict[int, Dict[str, Tuple[str, ...]]] = {1: {}, 2: {"pwm": ("rate", "factor", "mode"), "gpio": ("edge",)}}
PWM_MODES = ("capture",)
DISPLAY_UNITS = ("Hz", "rpm")
MODULE_NODES = {1: ("doc", "arg", "output"), 2: ("doc", "class", "warning", "symbol", "arg", "output")}
CLASSES = ("dangerous",)
# An argument that accepts a schedule of an earlier stage
SCHEDULER_PROPS: Dict[int, Tuple[str, ...]] = {1: (), 2: ("any_stage",)}
# An argument that names an instance of another module
STRING_PROPS: Dict[int, Tuple[str, ...]] = {1: (), 2: ("instance",)}
MODULE_PROPS: Dict[int, Tuple[str, ...]] = {1: (), 2: ("privileged",)}
KINDS = ("peripheral", "scheduler", "link", "const", "string")

# The conditions of a symbol of a module
SYMBOL_WHEN = ("param",)
# Width and height of a symbol are multiples of it: a port in the middle of a side is then on the grid of the editor
SYMBOL_STEP = 20
SYMBOL_OUTLINES = ("circle", "rectangle", "polygon", "path")
SYMBOL_SHAPES = ("circle", "rectangle", "polygon", "line", "curve", "text", "param-name")
# Shapes of a drawing that can turn with the block; a text is always read from the left
SYMBOL_TURNING = ("circle", "rectangle", "polygon", "line", "curve")
# A curve of a path counts as this number of straight segments, here and in the tools
SYMBOL_CURVE_SEGMENTS = 16
# Limits, so that a wrong file cannot stall the editor
SYMBOL_SIZE_MAX = 200
SYMBOL_NODES_MAX = 64
SYMBOL_POINTS_MAX = 64
SYMBOL_TEXT_MAX = 16
PORT_SIDES = ("left", "top", "right", "bottom")

# The size of the argument array of md_init() in src/core/module.c, which takes it from module_index.h
MD_MAX_ARGS = 16

C_IDENT_RE = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")

GENERATED = "Generated by builddef/lib/moddesc/moddesc.py, see docs/module_description_format.md. Do not edit."
PP_GENERATED = "Generated by builddef/lib/moddesc/moddesc.py, see docs/peripheral_descriptions.md. Do not edit."


class ModdescError(Exception):
    """A failure of a description or of the generation, with its location."""

    def __init__(self, where: str, message: str):
        super().__init__(f"[moddesc error]: {where}: {message}")


# ---------------------------------------------------------------------------
# Descriptions
# ---------------------------------------------------------------------------

@dataclass
class Item:
    """An argument, sig (name, mode, kind, type), or an output, sig (name, type), and its validated node, which
    holds the properties and the doc that the firmware does not contain. The type of a vector is `float[<size>]`."""

    sig: Tuple[str, ...]
    node: Node

    @property
    def line(self) -> int:
        return self.node.line

    @property
    def doc(self) -> str:
        return doc_text(self.node)


@dataclass
class SymbolUse:
    """A symbol that a module names, in the symbol file beside its description."""

    name: str
    # One of SYMBOL_WHEN, or None for the symbol that applies otherwise
    when: Optional[str]
    line: int


@dataclass
class Symbol:
    """A symbol of a .nfsym file: what the check against the modules needs, not its shapes."""

    name: str
    line: int
    # Its ports, by name, with their lines
    ports: Dict[str, int]
    has_param_name: bool


@dataclass
class Module:
    name: str
    path: str
    line: int
    doc: str
    args: List[Item]
    outputs: List[Item]
    # One of CLASSES, and the text that a tool shows before the module is used; independent of each other
    module_class: Optional[str] = None
    warning: Optional[str] = None
    symbols: List[SymbolUse] = field(default_factory=list)
    # The storage is in the memory of the kernel, since the firmware calls into it
    privileged: bool = False


@dataclass
class Unit:
    """A quantity of units.nfunits: its name in quantity expressions, the symbol of its unit, and its doc."""

    name: str
    symbol: str
    doc: str
    line: int


@dataclass(frozen=True)
class Numbered:
    """The instances of a peripheral type are numbered units, as UART3 or TIM4: storage argument `storage`, counted
    from 1, of each instance in the hardware description is its unit, and unit `first` is slot 0 of the tables of
    the driver that the generated `PERIPHERAL_INDEX_<TYPE>_UNITS` sizes."""

    storage: int
    first: int
    line: int


@dataclass(frozen=True)
class Unnumbered:
    """The instances of a peripheral type have no unit number, as gpio; the driver has no table per unit."""


Units = Union[Numbered, Unnumbered]


@dataclass
class PeripheralType:
    """A peripheral type; its args have sig (name, kind)."""

    name: str
    type: str
    line: int
    units: Units
    args: List[Item]


def doc_text(node: Node) -> str:
    """Returns the text of the doc child of a validated node."""
    return next(str(c.args[0]) for c in node.children if c.name == "doc")


class _Validator:
    def __init__(self, path: str, quantities: Collection[str] = ()):
        self.path = path
        self.quantities = quantities
        # Of the file, set by its header
        self.version = 1

    def error(self, node: Node, message: str) -> NoReturn:
        raise ModdescError(f"{self.path}:{node.line}", message)

    def props(self, node: Node, allowed: Sequence[str], required: Sequence[str]) -> None:
        for key in node.props:
            if key not in allowed:
                self.error(node, f"Unknown property {key} of {node.name}")
        for key in required:
            if key not in node.props:
                self.error(node, f"Missing property {key} of {node.name}")

    def one_arg(self, node: Node, what: str) -> str:
        if len(node.args) != 1 or not isinstance(node.args[0], str):
            self.error(node, f"Expected one string, the {what}, after {node.name}")
        return node.args[0]

    def name_arg(self, node: Node) -> str:
        name = self.one_arg(node, "name")
        if not C_IDENT_RE.match(name):
            self.error(node, f"Invalid name {name!r}")
        return name

    def string_prop(self, node: Node, key: str, choices: Optional[Sequence[str]] = None) -> str:
        value = node.props[key]
        if not isinstance(value, str):
            self.error(node, f"Expected string for {key}")
        if choices is not None and value not in choices:
            self.error(node, f"Invalid {key} {value}, expected one of {', '.join(choices)}")
        return value

    def doc(self, node: Node) -> None:
        docs = [c for c in node.children if c.name == "doc"]
        if len(docs) != 1:
            self.error(node, f"Expected one doc in {node.name} {node.args[0] if node.args else ''}".rstrip())
        doc = docs[0]
        if doc.props or doc.children:
            self.error(doc, "Expected only a string in doc")
        if not self.one_arg(doc, "text").strip():
            self.error(doc, "Empty doc")

    def children(self, node: Node, allowed: Sequence[str]) -> None:
        for child in node.children:
            if child.name not in allowed:
                self.error(child, f"Unknown node {child.name} in {node.name}")

    def quantity(self, node: Node, value_type: str) -> List[str]:
        """Validates the quantity of a value; returns its variables."""
        if value_type == "bool" or value_type in VALUELESS_TYPES:
            if "quantity" in node.props:
                self.error(node, f"Invalid quantity for {value_type}")
            return []
        if "quantity" not in node.props:
            self.error(node, f"Missing property quantity of {node.name}")
        expr = self.string_prop(node, "quantity")
        factors = re.split(r"([*/])", expr)
        variables = []
        for i, factor in enumerate(factors[0::2]):
            if factor == "1" and i == 0:
                continue
            if re.fullmatch(r"[a-z]", factor):
                variables.append(factor)
            elif factor not in self.quantities:
                self.error(node, f"Unknown quantity {factor!r} in {expr!r}")
        return variables

    def display_unit(self, node: Node, type_name: str) -> None:
        """Validates the unit in which host tools show a value."""
        if "unit" not in node.props:
            return
        self.string_prop(node, "unit", DISPLAY_UNITS)
        if type_name.partition("[")[0] != "float":
            self.error(node, f"Invalid unit for {type_name}")
        if node.props["quantity"] != DISPLAY_QUANTITY:
            self.error(node, f"Invalid unit for quantity {node.props['quantity']}, expected {DISPLAY_QUANTITY}")

    def range(self, node: Node, value_type: str, allow_default: bool) -> None:
        numeric = value_type in ("float", "int")
        bounds = {}
        for key in ("min", "max"):
            if key not in node.props:
                continue
            value = node.props[key]
            if not numeric:
                self.error(node, f"Invalid {key} for {value_type}")
            if isinstance(value, bool) or not isinstance(value, (int, float)):
                self.error(node, f"Expected number for {key}")
            if value_type == "int" and not isinstance(value, int):
                self.error(node, f"Expected integer for {key}")
            bounds[key] = value
        if "min" in bounds and "max" in bounds and bounds["min"] > bounds["max"]:
            self.error(node, "Invalid range, min > max")
        if "default" not in node.props:
            return
        if not allow_default:
            self.error(node, "Invalid default, only for a normal const argument")
        value = node.props["default"]
        if value_type == "bool":
            if not isinstance(value, bool):
                self.error(node, "Expected #true or #false for default")
            return
        if isinstance(value, bool) or not isinstance(value, (int, float)):
            self.error(node, "Expected number for default")
        if value_type == "int" and not isinstance(value, int):
            self.error(node, "Expected integer for default")
        if ("min" in bounds and value < bounds["min"]) or ("max" in bounds and value > bounds["max"]):
            self.error(node, "Invalid default, outside min to max")

    def bool_prop(self, node: Node, key: str) -> bool:
        """Returns a property that is #false where it is left out."""
        value = node.props.get(key, False)
        if not isinstance(value, bool):
            self.error(node, f"Expected #true or #false for {key}")
        return value

    def rate(self, node: Node, direction: str) -> None:
        """Validates the nominal rate of a schedule that the module is the source of."""
        if "rate" not in node.props:
            return
        if direction != "out":
            self.error(node, f"Invalid rate for dir={direction}")
        self.positive(node, "rate")

    def positive(self, node: Node, key: str) -> None:
        value = node.props[key]
        if isinstance(value, bool) or not isinstance(value, (int, float)):
            self.error(node, f"Expected number for {key}")
        if not 0 < value < math.inf:
            self.error(node, f"Invalid {key} {value}, expected more than 0")

    def peripheral_use(self, node: Node, type_name: str) -> None:
        """Validates what a module asks of a peripheral. `module()` checks the argument that `rate` names."""
        uses = USE_PROPS[self.version]
        for props in uses.values():
            for key in props:
                if key in node.props and key not in uses.get(type_name, ()):
                    self.error(node, f"Invalid {key} for type={type_name}")
        if "rate" in node.props and not isinstance(node.props["rate"], str):
            self.positive(node, "rate")
        if "factor" in node.props:
            if not isinstance(node.props.get("rate"), str):
                self.error(node, "Invalid factor, only beside a rate that names an argument")
            self.positive(node, "factor")
        if "mode" in node.props:
            self.string_prop(node, "mode", PWM_MODES)
        self.bool_prop(node, "edge")

    def link_type(self, node: Node) -> str:
        """Validates the type and the size of a link or an output; returns float[<size>] for a vector."""
        type_name = self.string_prop(node, "type", LINK_TYPES[self.version])
        if "size" not in node.props:
            return type_name
        if type_name != "float":
            self.error(node, f"Invalid size for {type_name}")
        if node.props.get("downsample", False):
            self.error(node, "Invalid downsample beside size")
        size = node.props["size"]
        if isinstance(size, bool) or not isinstance(size, int):
            self.error(node, "Expected integer for size")
        if not VECTOR_SIZE_MIN <= size <= VECTOR_SIZE_MAX:
            self.error(node, f"Invalid size {size}, expected {VECTOR_SIZE_MIN} to {VECTOR_SIZE_MAX}")
        return f"{type_name}[{size}]"

    def arg(self, node: Node) -> Tuple[Item, List[str]]:
        name = self.name_arg(node)
        if "kind" not in node.props:
            self.error(node, "Missing property kind of arg")
        kind = self.string_prop(node, "kind", KINDS)
        optional = self.bool_prop(node, "optional")
        mode = "optional" if optional else "normal"
        variables: List[str] = []
        if kind == "peripheral":
            uses = tuple(key for props in USE_PROPS[self.version].values() for key in props)
            self.props(node, ("kind", "optional", "type") + uses, ("type",))
            type_name = self.string_prop(node, "type", PERIPHERAL_TYPES)
            self.peripheral_use(node, type_name)
        elif kind == "scheduler":
            self.props(node, ("kind", "optional", "dir", "rate") + SCHEDULER_PROPS[self.version], ("dir",))
            type_name = self.string_prop(node, "dir", SCHEDULER_DIRS)
            self.bool_prop(node, "any_stage")
            if type_name != "in" and "any_stage" in node.props:
                self.error(node, "Invalid any_stage for dir=out")
            self.rate(node, type_name)
        elif kind == "string":
            self.props(node, ("kind", "optional") + STRING_PROPS[self.version], ())
            if "instance" in node.props:
                self.string_prop(node, "instance")
                if optional:
                    self.error(node, "Invalid optional beside instance")
            type_name = "-"
        else:
            extra = ("default",) if kind == "const" else (("downsample",) + SIZE_PROPS[self.version]
                                                          + LIST_PROPS[self.version])
            extra += UNIT_PROPS[self.version]
            self.props(node, ("kind", "optional", "type", "quantity", "min", "max") + extra, ("type",))
            type_name = self.string_prop(node, "type", VALUE_TYPES) if kind == "const" else self.link_type(node)
            variables = self.quantity(node, type_name)
            self.display_unit(node, type_name)
            self.range(node, type_name, kind == "const" and not optional)
            self.bool_prop(node, "downsample")
            if "list" in node.props:
                least = node.props["list"]
                if isinstance(least, bool) or least not in (0, 1):
                    self.error(node, "Expected 0 or 1 for list")
                if optional:
                    self.error(node, "Invalid optional beside list")
                mode = LIST_MODES[int(least)]
        self.children(node, ("doc",))
        self.doc(node)
        return Item((name, mode, kind, type_name), node), variables

    def output(self, node: Node) -> Tuple[Item, List[str]]:
        name = self.name_arg(node)
        extra = SIZE_PROPS[self.version] + UNIT_PROPS[self.version]
        self.props(node, ("type", "quantity", "min", "max") + extra, ("type",))
        type_name = self.link_type(node)
        variables = self.quantity(node, type_name)
        self.display_unit(node, type_name)
        self.range(node, type_name, False)
        self.children(node, ("doc",))
        self.doc(node)
        return Item((name, type_name), node), variables

    def module_text(self, node: Node, name: str) -> Optional[str]:
        """Returns the string of the child `name` of a module, class or warning, or None without one."""
        nodes = [c for c in node.children if c.name == name]
        if not nodes:
            return None
        if len(nodes) > 1:
            self.error(nodes[1], f"Duplicate {name}")
        if nodes[0].props or nodes[0].children:
            self.error(nodes[0], f"Expected only a string in {name}")
        return self.one_arg(nodes[0], "text" if name == "warning" else "class")

    def symbol_uses(self, node: Node) -> List[SymbolUse]:
        """Returns the symbols that a module names: none, or one without a condition and at most one for each."""
        uses: List[SymbolUse] = []
        for child in node.children:
            if child.name != "symbol":
                continue
            name = self.name_arg(child)
            self.props(child, ("when",), ())
            self.children(child, ())
            when = self.string_prop(child, "when", SYMBOL_WHEN) if "when" in child.props else None
            if any(u.when == when for u in uses):
                self.error(child, f"Duplicate symbol {f'when={when}' if when else 'without when'}")
            uses.append(SymbolUse(name, when, child.line))
        if uses and all(u.when is not None for u in uses):
            self.error(node, f"Missing symbol without when in module {node.args[0]}")
        return uses

    def module(self, node: Node) -> Module:
        name = self.name_arg(node)
        for key in node.props:
            if key not in MODULE_PROPS[self.version]:
                self.error(node, f"Unknown property {key} of module")
        allowed = MODULE_NODES[self.version]
        self.children(node, allowed)
        self.doc(node)
        order = [allowed.index(c.name) for c in node.children]
        if order != sorted(order):
            self.error(node, f"Invalid order in module {name}, expected {', '.join(allowed)}")
        module_class = self.module_text(node, "class")
        if module_class is not None and module_class not in CLASSES:
            self.error(node, f"Invalid class {module_class} of module {name}, expected one of {', '.join(CLASSES)}")
        warning = self.module_text(node, "warning")
        if warning is not None and not warning.strip():
            self.error(node, f"Empty warning of module {name}")
        # Dialogs and diagnostics show it as it is
        if warning is not None and any(ord(c) < 0x20 or ord(c) == 0x7F for c in warning):
            self.error(node, f"Invalid warning of module {name}, expected one line without control characters")
        module = Module(name, self.path, node.line, doc_text(node), [], [], module_class, warning,
                        self.symbol_uses(node), self.bool_prop(node, "privileged"))
        bound = set()
        out_vars = []
        for child in node.children:
            if child.name == "arg":
                if len(module.args) == MD_MAX_ARGS:
                    self.error(child, f"Too many args in module {name}, expected at most {MD_MAX_ARGS}")
                if module.args and module.args[-1].sig[1] in LIST_MODES:
                    self.error(child, f"Invalid arg after list {module.args[-1].sig[0]}")
                item, variables = self.arg(child)
                module.args.append(item)
                bound.update(variables)
            elif child.name == "output":
                item, variables = self.output(child)
                module.outputs.append(item)
                out_vars.append((child, variables))
                # An output that is the variable alone declares it, also for the other outputs. In a longer
                # expression, a letter without an argument is more likely a mistake.
                if variables == [child.props.get("quantity")]:
                    bound.update(variables)
        for items, what in ((module.args, "arg"), (module.outputs, "output")):
            seen = set()
            for item in items:
                if item.sig[0] in seen:
                    raise ModdescError(f"{self.path}:{item.line}", f"Duplicate {what} {item.sig[0]}")
                seen.add(item.sig[0])
        rates = {arg.sig[0] for arg in module.args if arg.sig[1:] == ("normal", "const", "int")}
        for arg in module.args:
            rate = arg.node.props.get("rate")
            if isinstance(rate, str) and rate not in rates:
                self.error(arg.node, f"Invalid rate {rate}, expected number or const argument of type int")
        for child, variables in out_vars:
            for var in variables:
                if var not in bound:
                    self.error(child, f"Unbound variable {var}")
        return module

    def header(self, nodes: List[Node], name: str, versions: Sequence[int]) -> Node:
        """Validates the header of a file; self.version becomes its version."""
        newest = versions[-1]
        if not nodes or nodes[0].name != name:
            line = nodes[0].line if nodes else 1
            raise ModdescError(f"{self.path}:{line}", f"Missing {name} version={newest} first")
        header = nodes[0]
        if header.args or header.children or set(header.props) != {"version"}:
            self.error(header, f"Expected {name} version={newest}")
        version = header.props["version"]
        if not isinstance(version, int) or isinstance(version, bool) or version not in versions:
            self.error(header, f"Unsupported version {version}, expected {' or '.join(map(str, versions))}")
        self.version = version
        return header

    def document(self, nodes: List[Node]) -> List[Module]:
        header = self.header(nodes, FORMAT_NAME, FORMAT_VERSIONS)
        modules = []
        for node in nodes[1:]:
            if node.name != "module":
                self.error(node, f"Unknown node {node.name}, expected module")
            modules.append(self.module(node))
        if not modules:
            self.error(header, "Missing module")
        names = set()
        for module in modules:
            if module.name in names:
                raise ModdescError(f"{self.path}:{module.line}", f"Duplicate module {module.name}")
            names.add(module.name)
        # Host tools write the lines that name an instance after all others of the stage. A module that runs in a schedule
        # would run later than its place says, and a line that names it could stand before it
        naming = {module.name for module in modules if any("instance" in arg.node.props for arg in module.args)}
        for module in modules:
            for arg in module.args:
                if module.name in naming and arg.node.props.get("dir") == "in":
                    self.error(arg.node, "Invalid dir=in in a module with instance")
                instance = arg.node.props.get("instance")
                if instance is None:
                    continue
                if instance not in names or instance == module.name:
                    self.error(arg.node, f"Invalid instance {instance}, expected another module of the file")
                if instance in naming:
                    self.error(arg.node, f"Invalid instance {instance}, a module with instance itself")
        return modules

    def unit(self, node: Node) -> Unit:
        name = self.name_arg(node)
        # A factor of one lowercase letter is a variable of the expression
        if re.fullmatch(r"[a-z]", name):
            self.error(node, f"Invalid name {name!r}, one letter is a quantity variable")
        self.props(node, ("symbol",), ("symbol",))
        symbol = self.string_prop(node, "symbol")
        if not symbol.strip():
            self.error(node, f"Empty symbol of unit {name}")
        self.children(node, ("doc",))
        self.doc(node)
        return Unit(name, symbol, doc_text(node), node.line)

    def units_document(self, nodes: List[Node]) -> List[Unit]:
        header = self.header(nodes, UNITS_FORMAT_NAME, UNITS_FORMAT_VERSIONS)
        units = []
        for node in nodes[1:]:
            if node.name != "unit":
                self.error(node, f"Unknown node {node.name}, expected unit")
            units.append(self.unit(node))
        if not units:
            self.error(header, "Missing unit")
        names = set()
        for unit in units:
            if unit.name in names:
                raise ModdescError(f"{self.path}:{unit.line}", f"Duplicate unit {unit.name}")
            names.add(unit.name)
        return units

    def points(self, node: Node, values: Sequence[object]) -> List[Tuple[float, float]]:
        """Returns the points of a node, given as x and y in turn."""
        if len(values) % 2 or any(isinstance(v, bool) or not isinstance(v, (int, float)) or not math.isfinite(v)
                                  for v in values):
            self.error(node, f"Expected pairs of numbers in {node.name}")
        return list(zip(values[0::2], values[1::2]))

    def shape(self, node: Node, extra: Tuple[str, ...] = ()) -> List[Tuple[float, float]]:
        """Validates a shape of a symbol, with the properties `extra` beside its own; returns the points that span it, with
        the corners of the box of a circle."""
        self.children(node, ())
        radius = 0.0
        if node.name in ("circle", "rectangle"):
            self.props(node, ("radius",) + extra, ("radius",) if node.name == "circle" else ())
            radius = node.props.get("radius", 0)
            if isinstance(radius, bool) or not isinstance(radius, (int, float)) or not 0 <= radius < math.inf:
                self.error(node, "Invalid radius, expected number >= 0")
        else:
            self.props(node, extra, ())
        if node.name == "text":
            if len(node.args) != 3 or not isinstance(node.args[2], str):
                self.error(node, "Expected x, y and a text after text")
            self.symbol_text(node, node.args[2])
            return self.points(node, node.args[:2])
        points = self.points(node, node.args)
        count = len(points)
        low = {"line": 2, "polygon": 3}.get(node.name)
        if low is not None and not low <= count <= SYMBOL_POINTS_MAX:
            self.error(node, f"Expected {low} to {SYMBOL_POINTS_MAX} points after {node.name}")
        fixed = {"circle": 1, "rectangle": 2, "curve": 4, "param-name": 1, "origin": 1}.get(node.name)
        if fixed is not None and count != fixed:
            self.error(node, f"Expected {fixed} point{'s' if fixed > 1 else ''} after {node.name}")
        if node.name == "circle":
            (x, y), = points
            if radius == 0:
                self.error(node, "Invalid radius, expected number > 0")
            return [(x - radius, y - radius), (x + radius, y + radius)]
        if node.name == "rectangle":
            (x1, y1), (x2, y2) = points
            if x1 >= x2 or y1 >= y2:
                self.error(node, "Invalid rectangle, expected the upper left corner first")
            if 2 * radius > min(x2 - x1, y2 - y1):
                self.error(node, "Invalid radius, more than half a side")
        return points

    def path_corners(self, node: Node) -> List[Tuple[float, float]]:
        """Validates a path; returns the corners of the polygon that it counts as."""
        self.props(node, (), ())
        self.children(node, ("line", "curve"))
        points = self.points(node, node.args)
        if len(points) != 1:
            self.error(node, "Expected 1 point after path")
        if not 2 <= len(node.children) <= SYMBOL_POINTS_MAX:
            self.error(node, f"Expected 2 to {SYMBOL_POINTS_MAX} nodes in path")
        for child in node.children:
            self.props(child, (), ())
            self.children(child, ())
            added = self.points(child, child.args)
            count = 1 if child.name == "line" else 3
            if len(added) != count:
                self.error(child, f"Expected {count} point{'s' if count > 1 else ''} after {child.name} in path")
            points += added if child.name == "line" else curve_points(points[-1], *added)
        # The end may close the path itself
        return points[:-1] if points[-1] == points[0] else points

    def bubble(self, node: Node) -> Tuple[float, float]:
        """Validates the bubble of an outline; returns its extent on the middle line."""
        self.props(node, ("radius",), ("radius",))
        self.children(node, ())
        values = [*node.args, node.props["radius"]]
        if len(values) != 2 or any(isinstance(v, bool) or not isinstance(v, (int, float)) or not math.isfinite(v)
                                   for v in values):
            self.error(node, "Expected number x and number radius in bubble")
        x, radius = values
        if radius <= 0:
            self.error(node, "Invalid radius, expected number > 0")
        return x - radius, x + radius

    def outline(self, node: Node, bubble: Optional[Node], width: int, height: int) -> None:
        """Validates the outline of a symbol. A line across the block in its direction meets it exactly twice, so a wire
        has one end at it. Together with the bubble, it touches all sides of the box, on which the ports stand."""
        points = self.path_corners(node) if node.name == "path" else self.shape(node)
        if node.name in ("polygon", "path"):
            if any(a == b for a, b in zip(points, points[1:] + points[:1])):
                self.error(node, f"Duplicate point in {node.name}")
            if not is_crossed_twice(points):
                self.error(node, "Invalid outline, expected two crossings at every height and centre inside")
        if bubble is not None:
            left, right = self.bubble(bubble)
            half = (right - left) / 2
            if left > max(x for x, _ in points) or right < min(x for x, _ in points):
                self.error(bubble, "Invalid bubble, expected no gap to the outline")
            points = [*points, (left, -half), (right, half)]
        xs, ys = zip(*points)
        if (min(xs), max(xs), min(ys), max(ys)) != (-width / 2, width / 2, -height / 2, height / 2):
            self.error(node, f"Invalid outline, expected to fill {width} x {height} around 0 0")

    def drawing(self, node: Node, width: int, height: int, origin: Tuple[float, float]) -> None:
        """Validates a shape of the drawing, whose points are relative to the origin. A shape without `turn` stays upright
        when the block is turned, while the outline and the origin turn: it lies within the box in all four directions."""
        points = self.shape(node, ("turn",) if node.name in SYMBOL_TURNING else ())
        x, y = origin
        directions = [((x, y), (width, height)), ((-x, y), (width, height)),
                      ((y, x), (height, width)), ((y, -x), (height, width))]
        if self.bool_prop(node, "turn"):
            # Turns together with the box, so one direction decides for all
            del directions[1:]
        for (ox, oy), (w, h) in directions:
            for px, py in points:
                if abs(ox + px) > w / 2 or abs(oy + py) > h / 2:
                    self.error(node, f"Point {px} {py} outside {w} x {h} with origin {ox} {oy}")

    def symbol_text(self, node: Node, text: str) -> None:
        if not text.strip() or len(text) > SYMBOL_TEXT_MAX or any(ord(c) < 0x20 or 0x7F <= ord(c) < 0xA0 for c in text):
            self.error(node, f"Invalid text {text!r}, expected 1 to {SYMBOL_TEXT_MAX} characters")

    def port(self, node: Node) -> str:
        name = self.name_arg(node)
        self.props(node, ("text", "side"), ())
        self.children(node, ())
        if not node.props:
            self.error(node, f"Missing text or side of port {name}")
        if "text" in node.props:
            self.symbol_text(node, self.string_prop(node, "text"))
        if "side" in node.props:
            self.string_prop(node, "side", PORT_SIDES)
        return name

    def symbol(self, node: Node) -> Symbol:
        name = self.name_arg(node)
        self.props(node, ("width", "height", "stretch"), ("width", "height"))
        sizes = []
        for key in ("width", "height"):
            value = node.props[key]
            if isinstance(value, bool) or not isinstance(value, int) or value % SYMBOL_STEP or \
                    not 0 < value <= SYMBOL_SIZE_MAX:
                self.error(node, f"Invalid {key} {value}, expected a multiple of {SYMBOL_STEP}, at most {SYMBOL_SIZE_MAX}")
            sizes.append(value)
        width, height = sizes
        self.children(node, SYMBOL_SHAPES + ("path", "bubble", "origin", "port"))
        if len(node.children) > SYMBOL_NODES_MAX:
            self.error(node, f"Too many nodes in symbol {name}, expected at most {SYMBOL_NODES_MAX}")
        symbol = Symbol(name, node.line, {}, False)
        if not node.children or node.children[0].name not in SYMBOL_OUTLINES:
            self.error(node, f"Missing outline of symbol {name} first, one of {', '.join(SYMBOL_OUTLINES)}")
        if self.bool_prop(node, "stretch") and node.children[0].name == "circle":
            self.error(node, f"Invalid stretch of symbol {name}, its outline is a circle")
        has_bubble = len(node.children) > 1 and node.children[1].name == "bubble"
        self.outline(node.children[0], node.children[1] if has_bubble else None, width, height)
        origin = (0.0, 0.0)
        for i, child in enumerate(node.children[2 if has_bubble else 1:]):
            if child.name in ("path", "bubble"):
                self.error(child, f"Invalid order in symbol {name}, expected a path as outline, one bubble after it")
            if child.name == "port":
                port = self.port(child)
                if port in symbol.ports:
                    self.error(child, f"Duplicate port {port}")
                symbol.ports[port] = child.line
                continue
            if symbol.ports:
                self.error(child, f"Invalid order in symbol {name}, expected outline, origin, shapes, ports")
            if child.name == "origin":
                if i != 0:
                    self.error(child, f"Invalid order in symbol {name}, expected outline, origin, shapes, ports")
                (origin,) = self.shape(child)
                continue
            self.drawing(child, width, height, origin)
            if child.name == "param-name":
                if symbol.has_param_name:
                    self.error(child, "Duplicate param-name")
                symbol.has_param_name = True
        return symbol

    def symbols_document(self, nodes: List[Node]) -> Dict[str, Symbol]:
        header = self.header(nodes, SYM_FORMAT_NAME, SYM_FORMAT_VERSIONS)
        symbols: Dict[str, Symbol] = {}
        for node in nodes[1:]:
            if node.name != "symbol":
                self.error(node, f"Unknown node {node.name}, expected symbol")
            symbol = self.symbol(node)
            if symbol.name in symbols:
                self.error(node, f"Duplicate symbol {symbol.name}")
            symbols[symbol.name] = symbol
        if not symbols:
            self.error(header, "Missing symbol")
        return symbols

    def pp_arg(self, node: Node) -> Item:
        name = self.name_arg(node)
        self.props(node, ("kind",), ("kind",))
        kind = self.string_prop(node, "kind", RESOURCE_KINDS)
        self.children(node, ("doc",))
        self.doc(node)
        return Item((name, kind), node)

    def pp_units(self, node: Node, type_name: str) -> Numbered:
        if node.args or node.children:
            self.error(node, "Expected only properties storage, first and shared in unit")
        self.props(node, ("storage", "first", "shared"), ("storage", "first"))
        if self.bool_prop(node, "shared") and type_name != "pwm":
            self.error(node, f"Invalid shared for type={type_name}")
        values = []
        for key, minimum in (("storage", 1), ("first", 0)):
            value = node.props[key]
            if isinstance(value, bool) or not isinstance(value, int) or value < minimum:
                self.error(node, f"Invalid {key} {value!r}, expected integer >= {minimum}")
            values.append(value)
        return Numbered(values[0], values[1], node.line)

    def pp_edge(self, node: Node, type_name: str) -> None:
        """Validates the limit of the edge interrupts of a gpio type."""
        if type_name != "gpio":
            self.error(node, f"Invalid edge for type={type_name}")
        if node.args or node.children or len(node.props) != 1:
            self.error(node, "Expected only property shared or max in edge")
        self.props(node, ("shared", "max"), ())
        if "shared" in node.props:
            self.string_prop(node, "shared", EDGE_SHARED)
            return
        value = node.props["max"]
        if isinstance(value, bool) or not isinstance(value, int) or value < 1:
            self.error(node, f"Invalid max {value!r}, expected integer >= 1")

    def peripheral(self, node: Node) -> PeripheralType:
        name = self.name_arg(node)
        self.props(node, ("type",), ("type",))
        type_name = self.string_prop(node, "type", PP_INTERFACE_TYPES)
        allowed = ("doc", "unit", "edge", "arg")
        self.children(node, allowed)
        self.doc(node)
        # doc, at most one unit and one edge, then the args
        order = [c.name for c in node.children]
        units: Units = Unnumbered()
        if order != sorted(order, key=allowed.index) or order.count("unit") > 1 or order.count("edge") > 1:
            self.error(node, f"Invalid order in peripheral {name}, expected doc, unit, edge, args")
        if "unit" in order:
            units = self.pp_units(node.children[order.index("unit")], type_name)
        if "edge" in order:
            self.pp_edge(node.children[order.index("edge")], type_name)
        pp = PeripheralType(name, type_name, node.line, units,
                            [self.pp_arg(c) for c in node.children if c.name == "arg"])
        seen = set()
        for item in pp.args:
            if item.sig[0] in seen:
                raise ModdescError(f"{self.path}:{item.line}", f"Duplicate arg {item.sig[0]}")
            seen.add(item.sig[0])
        return pp

    def pp_document(self, nodes: List[Node]) -> List[PeripheralType]:
        header = self.header(nodes, PP_FORMAT_NAME, PP_FORMAT_VERSIONS)
        pps = []
        for node in nodes[1:]:
            if node.name != "peripheral":
                self.error(node, f"Unknown node {node.name}, expected peripheral")
            pps.append(self.peripheral(node))
        if not pps:
            self.error(header, "Missing peripheral")
        names = set()
        for pp in pps:
            if pp.name in names:
                raise ModdescError(f"{self.path}:{pp.line}", f"Duplicate peripheral {pp.name}")
            names.add(pp.name)
        return pps


def curve_points(p0: Tuple[float, float], p1: Tuple[float, float], p2: Tuple[float, float],
                 p3: Tuple[float, float]) -> List[Tuple[float, float]]:
    """Returns the ends of the segments that a curve counts as, without its start. The last one is `p3` itself, as the
    outline is compared with the box without a tolerance."""
    points = []
    for i in range(1, SYMBOL_CURVE_SEGMENTS):
        t = i / SYMBOL_CURVE_SEGMENTS
        u = 1 - t
        points.append((u * u * u * p0[0] + 3 * u * u * t * p1[0] + 3 * u * t * t * p2[0] + t * t * t * p3[0],
                       u * u * u * p0[1] + 3 * u * u * t * p1[1] + 3 * u * t * t * p2[1] + t * t * t * p3[1]))
    return points + [p3]


def is_crossed_twice(points: Sequence[Tuple[float, float]]) -> bool:
    """Returns whether each horizontal line between the upper and the lower side of a closed polygon crosses it exactly
    twice, and 0 0 is inside. The polygon is then a chain down and a chain up that do not meet between the sides."""
    top, bottom = min(y for _, y in points), max(y for _, y in points)
    if not top < 0 < bottom:
        return False
    # From the last corner of the upper side on, so that the chain down comes first
    count = len(points)
    first = next(i for i in range(count) if points[i][1] == top and points[(i + 1) % count][1] != top)
    corners = [points[(first + i) % count] for i in range(count + 1)]
    chains: Tuple[List[Tuple[float, float]], List[Tuple[float, float]]] = ([corners[0]], [])
    sides: Dict[float, Set[bool]] = {top: set(), bottom: set()}
    for (ax, ay), (bx, by) in zip(corners, corners[1:]):
        if ay == by:
            # Along one of the two sides, and not back
            if ay not in sides or len(sides[ay] | {ax < bx}) > 1:
                return False
            sides[ay].add(ax < bx)
        elif ay < by:
            if chains[1]:
                return False
            chains[0].append((bx, by))
        else:
            if not chains[1]:
                chains[1].append((ax, ay))
            chains[1].append((bx, by))
    down, up = chains[0], chains[1][::-1]
    # Between two of these heights the distance changes linearly
    gaps = [_x_at(down, y) - _x_at(up, y) for y in sorted({y for _, y in points})]
    sign = 1 if max(gaps, key=abs) > 0 else -1
    if any(gap * sign <= 0 for gap in gaps[1:-1]) or gaps[0] * sign < 0 or gaps[-1] * sign < 0:
        return False
    return _x_at(down, 0) * _x_at(up, 0) < 0


def _x_at(chain: Sequence[Tuple[float, float]], y: float) -> float:
    """Returns the x of a chain, whose y rises, at a height within it."""
    for (ax, ay), (bx, by) in zip(chain, chain[1:]):
        if y <= by:
            # Exact at both ends
            return bx if y == by else ax + (bx - ax) * ((y - ay) / (by - ay))
    raise ValueError(y)


def _parse(path: str, text: str) -> List[Node]:
    try:
        return parse_kdl(path, text)
    except KdlError as e:
        raise ModdescError(e.where, e.message) from None


def _read(path: str) -> str:
    try:
        with open(path, encoding="utf-8") as f:
            return f.read()
    except OSError as e:
        raise ModdescError(path, f"Cannot read: {e.strerror}") from None


def parse_units(path: str, text: str) -> List[Unit]:
    """Parses and validates the quantity file units.nfunits; returns its units, in file order."""
    return _Validator(path).units_document(_parse(path, text))


def read_units(path: str) -> List[Unit]:
    return parse_units(path, _read(path))


def parse_description(path: str, text: str, units: Sequence[Unit]) -> List[Module]:
    """Parses and validates a module description file against the quantities of units; returns its modules."""
    return _Validator(path, {u.name for u in units}).document(_parse(path, text))


def read_description(path: str, units: Sequence[Unit]) -> List[Module]:
    return parse_description(path, _read(path), units)


def parse_symbols(path: str, text: str) -> Dict[str, Symbol]:
    """Parses and validates a symbol file; returns its symbols by name."""
    return _Validator(path).symbols_document(_parse(path, text))


def read_symbols(path: str) -> Dict[str, Symbol]:
    return parse_symbols(path, _read(path))


def check_symbols(descriptions: Dict[str, List[Module]], files: Dict[str, Dict[str, Symbol]]) -> None:
    """Checks the symbols that the modules name against the symbol files.

    `descriptions` gives the modules of each .nfmod by its path and `files` the
    symbols of each .nfsym. A module names symbols of the .nfsym beside its
    description, with the same name.
    """
    used = set()
    for path, modules in descriptions.items():
        sym_path = os.path.splitext(path)[0] + ".nfsym"
        for module in modules:
            links = {arg.sig[0] for arg in module.args if arg.sig[2] == "link"}
            for use in module.symbols:
                where = f"{path}:{use.line}"
                symbol = files.get(sym_path, {}).get(use.name)
                if symbol is None:
                    raise ModdescError(where, f"Unknown symbol {use.name}, expected in {sym_path}")
                used.add((sym_path, use.name))
                for port, line in symbol.ports.items():
                    if port not in links:
                        raise ModdescError(f"{sym_path}:{line}",
                                           f"Unknown port {port}, no link argument of module {module.name}")
                if symbol.has_param_name and use.when != "param":
                    raise ModdescError(where, f"Invalid symbol {use.name} without when=param, it has param-name")
    for sym_path, symbols in files.items():
        for symbol in symbols.values():
            if (sym_path, symbol.name) not in used:
                raise ModdescError(f"{sym_path}:{symbol.line}", f"Unused symbol {symbol.name}")


def parse_peripherals(path: str, text: str) -> List[PeripheralType]:
    """Parses and validates a peripheral type description file; returns its peripheral types."""
    return _Validator(path).pp_document(_parse(path, text))


def read_peripherals(path: str) -> List[PeripheralType]:
    return parse_peripherals(path, _read(path))


# ---------------------------------------------------------------------------
# C declarations
# ---------------------------------------------------------------------------

# The C names of the kinds and structural types, as the table "Kinds and
# structural types" of docs/module_description_format.md gives them. The
# names are built from the words of the description, so a word without a C
# constant fails the compile of the generated file.
MODES = {"normal": "MD_ARG_MODE_NORMAL", "optional": "MD_ARG_MODE_OPTIONAL", "list": "MD_ARG_MODE_LIST",
         "list_nonempty": "MD_ARG_MODE_LIST_NONEMPTY"}


def c_arg_type(kind: str) -> str:
    return "MD_ARG_TYPE_" + kind.upper()


def c_subtype(kind: str, type_name: str) -> str:
    if kind == "peripheral":
        # A peripheral of every type is PP_NONE: no type to check
        return "PP_NONE" if type_name == "any" else "PP_" + type_name.upper()
    if kind == "scheduler":
        return "SC_DIR_" + type_name.upper()
    if kind in ("link", "const"):
        vector = re.fullmatch(r"float\[(\d+)\]", type_name)
        if vector:
            return f"LK_TYPE_FLOAT_VECTOR({vector[1]})"
        return "LK_TYPE_" + type_name.upper()
    return "0"


def file_stem(path: str) -> str:
    """Returns the file name without its suffix, the prefix of its C names."""
    stem = os.path.splitext(os.path.basename(path))[0]
    if not C_IDENT_RE.match(stem):
        raise ModdescError(path, f"Invalid file name {stem}, expected C identifier")
    return stem


@dataclass
class CNames:
    """The C names of a module, or of a peripheral type, of the description file named `stem`."""

    stem: str
    module: str

    def own(self) -> bool:
        # A module named as its file drops the module name from its C names
        return self.module == self.stem

    @property
    def decl(self) -> str:
        return f"{self.stem}_md_{self.module}"

    @property
    def init(self) -> str:
        return f"{self.stem}_init" if self.own() else f"{self.stem}_{self.module}_init"

    @property
    def prefix(self) -> str:
        return self.stem if self.own() else f"{self.stem}_{self.module}"

    @property
    def storage(self) -> str:
        """The storage type of a peripheral type, its interface struct."""
        return f"{self.prefix}_if_t"

    @property
    def storage_size(self) -> str:
        """The size of the storage of a module, which MD_STORAGE() of core/module.h defines."""
        return f"{self.prefix}_storage_size"

    def arg_index(self, arg: str) -> str:
        return f"{self.prefix}_ARG_{arg}".upper()

    def rate(self, arg: str) -> str:
        return f"{self.prefix}_RATE_{arg}".upper()


def generate_header(path: str, modules: List[Module]) -> str:
    stem = file_stem(path)
    out = [f"/* {GENERATED} Source: {path} */", "", "#pragma once", "", '#include "core/module.h"']
    for module in modules:
        names = CNames(stem, module.name)
        out += [
            "",
            f"/* Module {module.name}: its declaration, its init function and the size of its storage, defined in {stem}.c,",
            " * the index of each argument in the args of the init function, and the rates of its schedules in Hz */",
            f"extern const md_decl_t {names.decl};",
            f"md_init_t {names.init};",
            f"extern const uint32_t {names.storage_size};",
        ]
        out += [f"#define {names.arg_index(arg.sig[0])} {i}" for i, arg in enumerate(module.args)]
        out += [f"#define {names.rate(arg.sig[0])} {float(arg.node.props['rate'])!r}f"
                for arg in module.args if arg.sig[2] == "scheduler" and "rate" in arg.node.props]
    return "\n".join(out) + "\n"


def generate_source(path: str, modules: List[Module], header: str) -> str:
    stem = file_stem(path)
    out = [f"/* {GENERATED} Source: {path} */", "", f'#include "{header}"', "", "#include <stddef.h>"]
    for module in modules:
        names = CNames(stem, module.name)
        args = "NULL"
        outputs = "NULL"
        if module.args:
            args = f"{names.decl}_args"
            out += ["", f"static const md_arg_decl_t {args}[] = {{"]
            for arg in module.args:
                name, mode, kind, type_name = arg.sig
                out.append(f'    {{ .name = "{name}", .mode = {MODES[mode]}, .type = {c_arg_type(kind)}, '
                           f".subtype = {c_subtype(kind, type_name)}"
                           f"{', .any_stage = true' if arg.node.props.get('any_stage') else ''} }},")
            out += ["    { 0 }", "};"]
        if module.outputs:
            outputs = f"{names.decl}_outputs"
            out += ["", f"static const lk_named_type_t {outputs}[] = {{"]
            for output in module.outputs:
                name, type_name = output.sig
                out.append(f'    {{ .name = "{name}", .type = {c_subtype("link", type_name)} }},')
            out += ["    LK_NULL_TYPE", "};"]
        out += [
            "",
            f"const md_decl_t {names.decl} = {{",
            f'    .name = "{module.name}",',
            f"    .args = {args},",
            f"    .outputs = {outputs},",
            f"    .init = {names.init},",
            f"    .storage_size = &{names.storage_size},",
            f"    .privileged = {'true' if module.privileged else 'false'}",
            "};",
        ]
    return "\n".join(out) + "\n"


def include_name(path: str, inc: Sequence[str], name: str) -> str:
    """Returns the include name of the file `name` beside the description path,
    relative to the first directory of inc that holds the description."""
    directory = os.path.dirname(os.path.abspath(path))
    for base in inc:
        rel = os.path.relpath(directory, os.path.abspath(base))
        if rel != ".." and not rel.startswith(".." + os.sep):
            return os.path.normpath(os.path.join(rel, name)).replace(os.sep, "/")
    raise ModdescError(path, f"Missing include directory of {path}, expected one of {', '.join(inc) or 'none'}")


def generate_pp_header(path: str, pps: List[PeripheralType]) -> str:
    stem = file_stem(path)
    out = [f"/* {PP_GENERATED} Source: {path} */", "", "#pragma once", "", '#include "core/peripheral.h"']
    for pp in pps:
        names = CNames(stem, pp.name)
        out += [
            "",
            f"/* Peripheral type {pp.name}: its declaration, its init function, defined in {stem}.c, and the",
            " * index of each argument in the resources of the interface (if_header_t.rscs) */",
            f"extern const pp_decl_t {names.decl};",
            f"pp_init_t {names.init};",
        ]
        out += [f"#define {names.arg_index(arg.sig[0])} {i}" for i, arg in enumerate(pp.args)]
    return "\n".join(out) + "\n"


def generate_pp_source(path: str, pps: List[PeripheralType], header: str, storage_header: str) -> str:
    stem = file_stem(path)
    out = [
        f"/* {PP_GENERATED} Source: {path} */",
        "",
        f'#include "{header}"',
        "",
        f"/* Defines the storage types, {', '.join(CNames(stem, pp.name).storage for pp in pps)} */",
        f'#include "{storage_header}"',
    ]
    for pp in pps:
        names = CNames(stem, pp.name)
        out += [
            "",
            f"const pp_decl_t {names.decl} = {{",
            f'    .name = "{pp.name}",',
            f"    .type = {c_subtype('peripheral', pp.type)},",
            f"    .num_rscs = {len(pp.args)},",
            f"    .init = {names.init},",
            f"    .storage_size = sizeof({names.storage})",
            "};",
        ]
    return "\n".join(out) + "\n"


def generate_index(descriptions: List[Tuple[str, List[Module], str]], out_c: str) -> Tuple[str, str]:
    """Returns module_index.c and module_index.h for (kdl, modules, header) of every description."""
    stems: Dict[str, str] = {}
    by_name: Dict[str, Tuple[str, CNames]] = {}
    for path, modules, _ in descriptions:
        stem = file_stem(path)
        if stem in stems:
            raise ModdescError(path, f"Duplicate file name, also {stems[stem]}")
        stems[stem] = path
        for module in modules:
            if module.name in by_name:
                raise ModdescError(f"{path}:{module.line}",
                                   f"Duplicate module {module.name}, also {by_name[module.name][0]}")
            by_name[module.name] = (path, CNames(stem, module.name))
    if not by_name:
        raise ModdescError(out_c, "Missing module descriptions")
    base = os.path.dirname(out_c)
    includes = sorted(os.path.relpath(header, base) for _, _, header in descriptions)
    # The CAP class numbers the modules by their position here. Sorted by
    # name, so the numbers do not depend on the order of the .pbb files.
    ordered = [by_name[name][1] for name in sorted(by_name)]
    source = [f"/* {GENERATED} */", "", '#include "module_index.h"', ""]
    source += [f'#include "{inc}"' for inc in includes]
    source += ["", "const md_decl_t *const module_index[] = {"]
    source += [f"    &{names.decl}," for names in ordered]
    source += ["};", "", "const int module_index_count = sizeof(module_index) / sizeof(module_index[0]);"]
    header = [
        f"/* {GENERATED} */",
        "",
        "#pragma once",
        "",
        '#include "core/module.h"',
        "",
        "/* Most arguments of a module type */",
        f"#define MD_MAX_ARGS {MD_MAX_ARGS}",
        "",
        "/* The module types of the target, sorted by name; the CAP class numbers them in this order. The count is a",
        " * variable, not a constant of this header: the header is the same for every target and set of modules, and the",
        " * compiler does not unroll the lookup loops over a count it cannot see. */",
        "extern const md_decl_t *const module_index[];",
        "extern const int module_index_count;",
    ]
    return "\n".join(source) + "\n", "\n".join(header) + "\n"


# ---------------------------------------------------------------------------
# Files
# ---------------------------------------------------------------------------

def write_if_changed(path: str, data: bytes) -> None:
    """Writes data to path, unless the file holds it already."""
    try:
        with open(path, "rb") as f:
            if f.read() == data:
                return
    except OSError:
        pass
    os.makedirs(os.path.dirname(path) or ".", exist_ok=True)
    with open(path + ".tmp", "wb") as f:
        f.write(data)
    os.replace(path + ".tmp", path)


def install(target: str, files: List[str]) -> None:
    """Copies the descriptions to the directory target, removing other files."""
    wanted: Dict[str, str] = {}
    for path in files:
        name = os.path.basename(path)
        if name in wanted:
            raise ModdescError(path, f"Duplicate file name {name}, also {wanted[name]}")
        wanted[name] = path
    os.makedirs(target, exist_ok=True)
    for name in os.listdir(target):
        if name not in wanted:
            os.remove(os.path.join(target, name))
    for path in files:
        with open(path, "rb") as f:
            write_if_changed(os.path.join(target, os.path.basename(path)), f.read())


def stamp(path: str) -> None:
    """Creates path, empty, if it is missing; never touches it otherwise."""
    if not os.path.exists(path):
        write_if_changed(path, b"")


def cmd_generate(args: argparse.Namespace) -> None:
    modules = read_description(args.kdl, read_units(args.units))
    write_if_changed(args.h, generate_header(args.kdl, modules).encode())
    write_if_changed(args.c, generate_source(args.kdl, modules, os.path.basename(args.h)).encode())


def cmd_peripheral(args: argparse.Namespace) -> None:
    pps = read_peripherals(args.kdl)
    storage_header = include_name(args.kdl, args.inc, file_stem(args.kdl) + ".h")
    write_if_changed(args.h, generate_pp_header(args.kdl, pps).encode())
    write_if_changed(args.c, generate_pp_source(args.kdl, pps, os.path.basename(args.h), storage_header).encode())


def cmd_index(args: argparse.Namespace) -> None:
    if len(args.kdl) != len(args.headers):
        raise ModdescError(args.c, f"Expected one header per description, {len(args.headers)} for {len(args.kdl)}")
    units = read_units(args.units)
    descriptions = [(path, read_description(path, units), header) for path, header in zip(args.kdl, args.headers)]
    check_symbols({path: modules for path, modules, _ in descriptions},
                  {path: read_symbols(path) for path in args.symbols})
    source, header = generate_index(descriptions, args.c)
    write_if_changed(args.h, header.encode())
    write_if_changed(args.c, source.encode())


def arguments() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description="Generates module and peripheral type declarations from their descriptions")
    commands = parser.add_subparsers(dest="command", required=True)
    gen = commands.add_parser("generate", help="declarations of one description")
    gen.add_argument("--units", required=True, help="the quantities, units.nfunits")
    gen.add_argument("--c", required=True, help="output, the C file")
    gen.add_argument("--h", required=True, help="output, the header")
    gen.add_argument("kdl", help="the description")
    gen.set_defaults(run=cmd_generate)
    per = commands.add_parser("peripheral", help="declarations of one peripheral type description")
    per.add_argument("--c", required=True, help="output, the C file")
    per.add_argument("--h", required=True, help="output, the header")
    per.add_argument("--inc", nargs="*", default=[], help="directories that headers are included relative to")
    per.add_argument("kdl", help="the description")
    per.set_defaults(run=cmd_peripheral)
    index = commands.add_parser("index", help="table of the modules of a target")
    index.add_argument("--units", required=True, help="the quantities, units.nfunits")
    index.add_argument("--c", required=True, help="output, the C file")
    index.add_argument("--h", required=True, help="output, the header")
    index.add_argument("--kdl", nargs="*", default=[], help="the descriptions of the target")
    index.add_argument("--symbols", nargs="*", default=[], help="the symbol files of the target")
    index.add_argument("--headers", nargs="*", default=[], help="the _md.h of each description")
    index.set_defaults(run=cmd_index)
    inst = commands.add_parser("install", help="copy the descriptions")
    inst.add_argument("--dir", required=True, help="output directory")
    inst.add_argument("kdl", nargs="*", default=[], help="the descriptions")
    inst.set_defaults(run=lambda a: install(a.dir, a.kdl))
    stp = commands.add_parser("stamp", help="create a stamp file")
    stp.add_argument("file")
    stp.set_defaults(run=lambda a: stamp(a.file))
    return parser


def main() -> int:
    args = arguments().parse_args()
    try:
        args.run(args)
    except ModdescError as e:
        print(e, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
