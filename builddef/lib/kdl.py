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

"""Parses the subset of KDL v2 that the description files of the build use.

The subset is specified in docs/module_description_format.md, section "KDL
subset". Anything outside it is rejected with an error that names the
construct. The languages of builddef/lib/ that read KDL files import this
module; their rules list it as a dependency.
"""

from __future__ import annotations

import re
from dataclasses import dataclass
from typing import Dict, List, NoReturn, Tuple, Union


class KdlError(Exception):
    """A failure to parse a document, with its location (`path:line`)."""

    def __init__(self, where: str, message: str):
        super().__init__(f"[kdl error]: {where}: {message}")
        self.where = where
        self.message = message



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
# Hexadecimal integers, for addresses; without the `_` separators of KDL v2
_HEX_RE = re.compile(r"[+-]?0x[0-9a-fA-F]+")
_KEYWORDS = {"#true": True, "#false": False}
_ESCAPES = {'"': '"', "\\": "\\", "n": "\n", "t": "\t"}
# Bare words that KDL v2 reserves; never identifiers
_RESERVED = {"true", "false", "null", "inf", "-inf", "nan"}
# Strings that are written without quotes, fewer than KDL v2 allows
_BARE_RE = re.compile(r"[A-Za-z_][A-Za-z0-9_-]*")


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
        raise KdlError(f"{self.path}:{self.line}", message)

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
        if _HEX_RE.fullmatch(word):
            return ("number", int(word, 16), self.line)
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
        raise KdlError(f"{self.path}:{line}", message)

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


def quote_string(value: str) -> str:
    """Returns the quoted KDL string of a value."""
    escapes = {char: f"\\{esc}" for esc, char in _ESCAPES.items()}
    return '"' + "".join(escapes.get(c, c) for c in value) + '"'


def format_string(value: str) -> str:
    """Returns the KDL string of a value, without quotes when it is a valid identifier."""
    if _BARE_RE.fullmatch(value) and value not in _RESERVED:
        return value
    return quote_string(value)


def format_nodes(nodes: List[Node], indent: str = "") -> str:
    """Returns the text of the nodes, which parse_kdl() reads back as equal nodes.

    The arguments of children are quoted also when they are valid identifiers,
    so that a text of one word looks as one of several.
    """
    out = []
    for node in nodes:
        words = [node.name]
        for arg in node.args:
            quoted = indent and isinstance(arg, str)
            words.append(quote_string(arg) if quoted else _format_value(arg))
        words += [f"{key}={_format_value(value)}" for key, value in node.props.items()]
        line = indent + " ".join(words)
        if node.children:
            line += " {\n" + format_nodes(node.children, indent + "    ") + indent + "}"
        out.append(line + "\n")
    return "".join(out)


def _format_value(value: Value) -> str:
    if isinstance(value, bool):
        return "#true" if value else "#false"
    return format_string(value) if isinstance(value, str) else repr(value)


def parse_kdl(path: str, text: str) -> List[Node]:
    """Parses a document of the KDL subset into its top-level nodes."""
    parser = _Parser(path, text)
    nodes = parser.nodes("eof")
    return nodes
