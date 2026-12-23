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

"""Checks the module descriptions of a target and copies them to its output.

The format and the checks are specified in docs/module_descriptions.md. The
KDL parser reads the subset of KDL v2 defined there and rejects the rest.

    moddesc.py --helper <program> --outdir <dir> [--native]
        --checked <kdl>... --unchecked <kdl>... --sources <c>...

Each description is parsed and validated. Each module C file of `--sources`
needs a description beside it, and the reverse. The modules of `--checked`
are compared with the declarations that `<program> --modules` prints (the
native build). The modules of `--unchecked` are not, and must be missing
from that output. `--native` says that `--sources` are those of the helper,
so every module it prints is also found in them. On success, every
description is copied to `<dir>/modules/`, and other files there are removed.
"""

from __future__ import annotations

import argparse
import os
import re
import subprocess
import sys
from dataclasses import dataclass
from typing import Dict, List, NoReturn, Optional, Sequence, Tuple, Union

FORMAT_NAME = "nodeflight-modules"
FORMAT_VERSION = 1

# The quantity table of docs/module_descriptions.md, by name: the unit of the
# firmware for each. Keep both in sync.
QUANTITIES = {
    "time": "s",
    "temperature": "°C",
    "angle": "rad",
    "acceleration": "g",
}

PERIPHERAL_TYPES = ("any", "gpio", "serial", "pwm", "spi")
SCHEDULER_DIRS = ("in", "out")
VALUE_TYPES = ("float", "bool", "int")
KINDS = ("peripheral", "scheduler", "link", "const", "string")

# Locates module declarations in C sources by name only, to pair each C file
# with its description; the declarations themselves come from the helper
MD_DECL_RE = re.compile(r"^[ \t]*MD_DECL\([ \t]*([A-Za-z_][A-Za-z0-9_]*)[ \t]*,", re.MULTILINE)
C_IDENT_RE = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")


class ModdescError(Exception):
    """A failure of a description or of the check, with its location."""

    def __init__(self, where: str, message: str):
        super().__init__(f"[moddesc error]: {where}: {message}")


# ---------------------------------------------------------------------------
# KDL subset
# ---------------------------------------------------------------------------

Value = Union[str, int, float, bool]


@dataclass
class Node:
    name: str
    args: List[Value]
    props: Dict[str, Value]
    children: List["Node"]
    line: int


# Characters that end a bare identifier, as in KDL v2
_NON_IDENT = set('\\/(){};[]="#') | set(" \t\r\n")
_NUMBER_RE = re.compile(r"[+-]?[0-9]+(\.[0-9]+)?([eE][+-]?[0-9]+)?")
_KEYWORDS = {"#true": True, "#false": False}
_ESCAPES = {'"': '"', "\\": "\\", "n": "\n", "t": "\t"}
# Bare words that KDL v2 reserves; never identifiers
_RESERVED = {"true", "false", "null", "inf", "-inf", "nan"}


class _Lexer:
    """Splits the text into tokens: (kind, value, line).

    Kinds: 'ident', 'string', 'number', 'bool', '=', '{', '}', 'end' (a
    newline or ';'), and 'eof'.
    """

    def __init__(self, path: str, text: str):
        self.path = path
        self.text = text
        self.pos = 0
        self.line = 1

    def error(self, message: str) -> NoReturn:
        raise ModdescError(f"{self.path}:{self.line}", message)

    def tokens(self) -> List[Tuple[str, Value, int]]:
        out: List[Tuple[str, Value, int]] = []
        text = self.text
        while self.pos < len(text):
            c = text[self.pos]
            if c in " \t":
                self.pos += 1
            elif c == "\r" and text.startswith("\r\n", self.pos):
                self.pos += 1
            elif c == "\n":
                out.append(("end", "\n", self.line))
                self.pos += 1
                self.line += 1
            elif c == ";":
                out.append(("end", ";", self.line))
                self.pos += 1
            elif text.startswith("//", self.pos):
                end = text.find("\n", self.pos)
                self.pos = len(text) if end < 0 else end
            elif text.startswith("/*", self.pos):
                self.error("Unsupported KDL: block comment")
            elif text.startswith("/-", self.pos):
                self.error("Unsupported KDL: slashdash comment")
            elif c in "={}":
                out.append((c, c, self.line))
                self.pos += 1
            elif c == '"':
                out.append(("string", self.string(), self.line))
            elif c == "#":
                out.append(self.keyword())
            elif c == "(":
                self.error("Unsupported KDL: type annotation")
            elif c == "\\":
                self.error("Unsupported KDL: line continuation")
            elif c in _NON_IDENT:
                self.error(f"Invalid character {c!r}")
            else:
                out.append(self.word())
        out.append(("eof", "", self.line))
        return out

    def string(self) -> str:
        text = self.text
        if text.startswith('"""', self.pos):
            self.error("Unsupported KDL: multi-line string")
        self.pos += 1
        chars = []
        while True:
            if self.pos >= len(text) or text[self.pos] == "\n":
                self.error("Unterminated string")
            c = text[self.pos]
            if c == '"':
                self.pos += 1
                return "".join(chars)
            if c == "\\":
                esc = text[self.pos + 1:self.pos + 2]
                if esc not in _ESCAPES:
                    self.error(f"Unsupported KDL: escape \\{esc}")
                chars.append(_ESCAPES[esc])
                self.pos += 2
            else:
                chars.append(c)
                self.pos += 1

    def keyword(self) -> Tuple[str, Value, int]:
        start = self.pos
        self.pos += 1
        while self.pos < len(self.text) and self.text[self.pos] not in _NON_IDENT:
            self.pos += 1
        word = self.text[start:self.pos]
        if word.startswith('#"') or self.text.startswith('"', self.pos):
            self.error("Unsupported KDL: raw string")
        if word not in _KEYWORDS:
            self.error(f"Unsupported KDL: keyword {word}")
        return ("bool", _KEYWORDS[word], self.line)

    def word(self) -> Tuple[str, Value, int]:
        start = self.pos
        while self.pos < len(self.text) and self.text[self.pos] not in _NON_IDENT:
            self.pos += 1
        word = self.text[start:self.pos]
        number = _NUMBER_RE.fullmatch(word)
        if number:
            if number.group(1) is None and number.group(2) is None:
                return ("number", int(word), self.line)
            return ("number", float(word), self.line)
        if re.match(r"[+-]?\.?[0-9]", word):
            self.error(f"Unsupported KDL: number {word}")
        if word in _RESERVED:
            self.error(f"Invalid identifier {word}, reserved by KDL")
        return ("ident", word, self.line)


class _Parser:
    def __init__(self, path: str, text: str):
        self.path = path
        self.tokens = _Lexer(path, text).tokens()
        self.pos = 0

    def peek(self) -> Tuple[str, Value, int]:
        return self.tokens[self.pos]

    def take(self) -> Tuple[str, Value, int]:
        tok = self.tokens[self.pos]
        self.pos += 1
        return tok

    def error(self, line: int, message: str) -> NoReturn:
        raise ModdescError(f"{self.path}:{line}", message)

    def skip_ends(self) -> None:
        while self.peek()[0] == "end":
            self.pos += 1

    def nodes(self, closing: str) -> List[Node]:
        out = []
        self.skip_ends()
        while self.peek()[0] != closing:
            out.append(self.node())
            self.skip_ends()
        return out

    def node(self) -> Node:
        kind, name, line = self.take()
        if kind != "ident":
            self.error(line, f"Expected node name, got {kind} {name!r}")
        node = Node(str(name), [], {}, [], line)
        while True:
            kind, value, tline = self.peek()
            if kind in ("end", "eof", "}"):
                return node
            if kind == "{":
                self.take()
                node.children = self.nodes("}")
                self.take()
                kind, value, tline = self.peek()
                if kind not in ("end", "eof", "}"):
                    self.error(tline, f"Expected end of node {node.name} after children")
                return node
            self.take()
            if self.peek()[0] == "=":
                self.take()
                if kind != "ident":
                    self.error(tline, f"Unsupported KDL: property key {value!r}, not a bare identifier")
                vkind, pvalue, vline = self.take()
                if vkind not in ("ident", "string", "number", "bool"):
                    self.error(vline, f"Expected value of property {value}")
                if value in node.props:
                    self.error(tline, f"Duplicate property {value}")
                node.props[str(value)] = pvalue
            elif kind in ("ident", "string", "number", "bool"):
                node.args.append(value)
            else:
                self.error(tline, f"Unexpected {kind!r} in node {node.name}")


def parse_kdl(path: str, text: str) -> List[Node]:
    """Parses a document of the KDL subset into its top-level nodes."""
    parser = _Parser(path, text)
    nodes = parser.nodes("eof")
    return nodes


# ---------------------------------------------------------------------------
# Descriptions
# ---------------------------------------------------------------------------

# A declaration as the helper prints it, and as a description gives it:
# arguments (name, mode, kind, type), outputs (name, type)
ArgSig = Tuple[str, str, str, str]
OutSig = Tuple[str, str]


@dataclass
class Item:
    sig: Tuple[str, ...]
    line: int


@dataclass
class Module:
    name: str
    path: str
    line: int
    args: List[Item]
    outputs: List[Item]


@dataclass
class Declaration:
    args: List[ArgSig]
    outputs: List[OutSig]


class _Validator:
    def __init__(self, path: str):
        self.path = path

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
        if value_type == "bool":
            if "quantity" in node.props:
                self.error(node, "Invalid quantity for bool")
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
            elif factor not in QUANTITIES:
                self.error(node, f"Unknown quantity {factor!r} in {expr!r}")
        return variables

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

    def arg(self, node: Node) -> Tuple[Item, List[str]]:
        name = self.name_arg(node)
        if "kind" not in node.props:
            self.error(node, "Missing property kind of arg")
        kind = self.string_prop(node, "kind", KINDS)
        optional = node.props.get("optional", False)
        if not isinstance(optional, bool):
            self.error(node, "Expected #true or #false for optional")
        mode = "optional" if optional else "normal"
        variables: List[str] = []
        if kind == "peripheral":
            self.props(node, ("kind", "optional", "type"), ("type",))
            type_name = self.string_prop(node, "type", PERIPHERAL_TYPES)
        elif kind == "scheduler":
            self.props(node, ("kind", "optional", "dir"), ("dir",))
            type_name = self.string_prop(node, "dir", SCHEDULER_DIRS)
        elif kind == "string":
            self.props(node, ("kind", "optional"), ())
            type_name = "-"
        else:
            extra = ("default",) if kind == "const" else ()
            self.props(node, ("kind", "optional", "type", "quantity", "min", "max") + extra, ("type",))
            type_name = self.string_prop(node, "type", VALUE_TYPES)
            variables = self.quantity(node, type_name)
            self.range(node, type_name, kind == "const" and not optional)
        self.children(node, ("doc",))
        self.doc(node)
        return Item((name, mode, kind, type_name), node.line), variables

    def output(self, node: Node) -> Tuple[Item, List[str]]:
        name = self.name_arg(node)
        self.props(node, ("type", "quantity", "min", "max"), ("type",))
        type_name = self.string_prop(node, "type", VALUE_TYPES)
        variables = self.quantity(node, type_name)
        self.range(node, type_name, False)
        self.children(node, ("doc",))
        self.doc(node)
        return Item((name, type_name), node.line), variables

    def module(self, node: Node) -> Module:
        name = self.name_arg(node)
        if node.props:
            self.error(node, f"Unknown property {next(iter(node.props))} of module")
        self.children(node, ("doc", "arg", "output"))
        self.doc(node)
        rank = {"doc": 0, "arg": 1, "output": 2}
        order = [rank[c.name] for c in node.children]
        if order != sorted(order):
            self.error(node, f"Invalid order in module {name}, expected doc, args, outputs")
        module = Module(name, self.path, node.line, [], [])
        arg_vars = set()
        out_vars = []
        for child in node.children:
            if child.name == "arg":
                item, variables = self.arg(child)
                module.args.append(item)
                arg_vars.update(variables)
            elif child.name == "output":
                item, variables = self.output(child)
                module.outputs.append(item)
                out_vars.append((child, variables))
        for items, what in ((module.args, "arg"), (module.outputs, "output")):
            seen = set()
            for item in items:
                if item.sig[0] in seen:
                    raise ModdescError(f"{self.path}:{item.line}", f"Duplicate {what} {item.sig[0]}")
                seen.add(item.sig[0])
        for child, variables in out_vars:
            for var in variables:
                if var not in arg_vars:
                    self.error(child, f"Unbound quantity variable {var}, in no arg")
        return module

    def document(self, nodes: List[Node]) -> List[Module]:
        if not nodes or nodes[0].name != FORMAT_NAME:
            line = nodes[0].line if nodes else 1
            raise ModdescError(f"{self.path}:{line}", f"Missing {FORMAT_NAME} version={FORMAT_VERSION} first")
        header = nodes[0]
        if header.args or header.children or set(header.props) != {"version"}:
            self.error(header, f"Expected {FORMAT_NAME} version={FORMAT_VERSION}")
        if header.props["version"] != FORMAT_VERSION or isinstance(header.props["version"], bool):
            self.error(header, f"Unsupported version {header.props['version']}, expected {FORMAT_VERSION}")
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
        return modules


def parse_description(path: str, text: str) -> List[Module]:
    """Parses and validates a description file; returns its modules."""
    return _Validator(path).document(parse_kdl(path, text))


# ---------------------------------------------------------------------------
# Check
# ---------------------------------------------------------------------------

def parse_helper(text: str, where: str) -> Dict[str, Declaration]:
    """Parses the output of `nodeflight --modules`."""
    decls: Dict[str, Declaration] = {}
    current: Optional[Declaration] = None
    for number, line in enumerate(text.splitlines(), 1):
        words = line.split(" ")
        if words[0] == "module" and len(words) == 2:
            current = Declaration([], [])
            decls[words[1]] = current
        elif words[0] == "arg" and len(words) == 5 and current is not None:
            current.args.append((words[1], words[2], words[3], words[4]))
        elif words[0] == "output" and len(words) == 3 and current is not None:
            current.outputs.append((words[1], words[2]))
        else:
            raise ModdescError(f"{where}:{number}", f"Invalid helper line {line!r}")
    return decls


def compare(module: Module, decl: Declaration) -> List[str]:
    """Compares a description with its declaration; returns the errors."""
    errors = []
    fields = {"arg": ("name", "mode", "kind", "type"), "output": ("name", "type")}
    for what, items, sigs in (("arg", module.args, decl.args), ("output", module.outputs, decl.outputs)):
        for i, (item, sig) in enumerate(zip(items, sigs), 1):
            for field, ours, theirs in zip(fields[what], item.sig, sig):
                if ours != theirs:
                    errors.append(f"{module.path}:{item.line}: {module.name} {what} {i} {item.sig[0]}: "
                                  f"{field} {ours}, MD_DECL {theirs}")
        if len(items) != len(sigs):
            errors.append(f"{module.path}:{module.line}: {module.name}: {what} count {len(items)}, "
                          f"MD_DECL {len(sigs)}")
    return errors


def sibling(path: str, ext: str) -> str:
    return os.path.splitext(path)[0] + ext


def check(helper: str, checked: List[str], unchecked: List[str], sources: List[str],
          native: bool) -> List[str]:
    """Runs every check of the target; returns the errors."""
    errors: List[str] = []

    described: Dict[str, List[Module]] = {}
    for path in checked + unchecked:
        try:
            with open(path, encoding="utf-8") as f:
                described[path] = parse_description(path, f.read())
        except ModdescError as e:
            errors.append(str(e))
        except OSError as e:
            errors.append(f"[moddesc error]: {path}: Cannot read: {e.strerror}")
    if errors:
        return errors

    names = {}
    for path in checked + unchecked:
        base = os.path.basename(path)
        if base in names:
            errors.append(f"[moddesc error]: {path}: Duplicate file name, also {names[base]}")
        names[base] = path

    # Pairing of C files and descriptions, by the names of MD_DECL
    declared_in: Dict[str, str] = {}
    descriptions = set(checked) | set(unchecked)
    for source in sources:
        if not source.endswith(".c"):
            continue
        with open(source, encoding="utf-8", errors="replace") as f:
            found = MD_DECL_RE.findall(f.read())
        if not found:
            continue
        for name in found:
            declared_in[name] = source
        kdl = sibling(source, ".kdl")
        if kdl not in descriptions:
            errors.append(f"[moddesc error]: {source}: Missing description {os.path.basename(kdl)}")
            continue
        ours = {m.name for m in described[kdl]}
        for name in found:
            if name not in ours:
                errors.append(f"[moddesc error]: {kdl}: Missing module {name}, declared in {source}")
    source_set = set(sources)
    for path, modules in described.items():
        source = sibling(path, ".c")
        if source not in source_set:
            errors.append(f"[moddesc error]: {path}: Missing source {os.path.basename(source)} in build")
            continue
        for module in modules:
            if declared_in.get(module.name) != source:
                errors.append(f"[moddesc error]: {path}:{module.line}: Unknown module {module.name}, "
                              f"no MD_DECL in {os.path.basename(source)}")

    # Comparison with the declarations of the native build
    result = subprocess.run([helper, "--modules"], capture_output=True, text=True)
    if result.returncode != 0:
        errors.append(f"[moddesc error]: {helper}: Helper failed, status {result.returncode}")
        return errors
    decls = parse_helper(result.stdout, helper)
    for path in checked:
        for module in described[path]:
            if module.name not in decls:
                errors.append(f"[moddesc error]: {path}:{module.line}: Module {module.name} not in native build, "
                              "list as unchecked")
            else:
                errors.extend(f"[moddesc error]: {e}" for e in compare(module, decls[module.name]))
    for path in unchecked:
        for module in described[path]:
            if module.name in decls:
                errors.append(f"[moddesc error]: {path}:{module.line}: Module {module.name} in native build, "
                              "list as checked")
    if native:
        for name in decls:
            if name not in declared_in:
                errors.append(f"[moddesc error]: {helper}: Module {name} without MD_DECL line in sources")
    return errors


def install(outdir: str, files: List[str]) -> None:
    """Copies the descriptions to outdir/modules/, removing other files."""
    target = os.path.join(outdir, "modules")
    os.makedirs(target, exist_ok=True)
    wanted = {os.path.basename(p) for p in files}
    for name in os.listdir(target):
        if name not in wanted:
            os.remove(os.path.join(target, name))
    for path in files:
        dest = os.path.join(target, os.path.basename(path))
        with open(path, "rb") as f:
            data = f.read()
        with open(dest + ".tmp", "wb") as f:
            f.write(data)
        os.replace(dest + ".tmp", dest)


def arguments() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description="Checks and copies module descriptions")
    parser.add_argument("--helper", required=True, help="native program that prints the declarations")
    parser.add_argument("--outdir", required=True, help="output directory of the target")
    parser.add_argument("--native", action="store_true", help="sources are those of the helper")
    parser.add_argument("--checked", nargs="*", default=[], help="descriptions compared with the helper")
    parser.add_argument("--unchecked", nargs="*", default=[], help="descriptions of modules native lacks")
    parser.add_argument("--sources", nargs="*", default=[], help="C sources of the target")
    return parser


def main() -> int:
    args = arguments().parse_args()
    try:
        errors = check(args.helper, args.checked, args.unchecked, args.sources, args.native)
    except ModdescError as e:
        errors = [str(e)]
    if errors:
        for error in errors:
            print(error, file=sys.stderr)
        return 1
    install(args.outdir, args.checked + args.unchecked)
    return 0


if __name__ == "__main__":
    sys.exit(main())
