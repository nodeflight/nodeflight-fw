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

from __future__ import annotations

import argparse
import tomllib
import sys
import os
import doctest

from dataclasses import dataclass
from typing import BinaryIO, Any, Dict, Type, List, Iterable, Set, Tuple


def indent(input: Iterable[str]) -> Iterable[str]:
    for line in input:
        yield "  " + line


def clamp(v, minv, maxv):
    return max(minv, min(v, maxv))


class BitField:
    byte_idx: int
    shift: int
    start_bit: int
    stop_bit: int

    def __init__(
        self, byte_idx: int, shift: int, start_bit: int, stop_bit: int
    ) -> None:
        self.byte_idx = byte_idx
        self.shift = shift
        self.start_bit = start_bit
        self.stop_bit = stop_bit

    def __repr__(self):
        return f"BitField({self.byte_idx}, {self.shift}, {self.start_bit}, {self.stop_bit})"

    def is_full_byte(self):
        return self.start_bit == 0 and self.stop_bit == 8

    @property
    def shift_pack(self):
        if self.shift < 0:
            return f">> {-self.shift}"
        elif self.shift > 0:
            return f"<< {self.shift}"
        else:
            return ""

    @property
    def shift_unpack(self):
        if self.shift < 0:
            return f"<< {-self.shift}"
        elif self.shift > 0:
            return f">> {self.shift}"
        else:
            return ""

    @property
    def mask(self):
        return (1 << self.stop_bit) - (1 << self.start_bit)


class BitModel:
    """
    Model bit packing of byte sequences

    >>> bm = BitModel()
    >>> bm.offset
    0
    >>> bm.align(4)
    >>> bm.offset
    0
    >>> list(bm.assign(3))
    [BitField(0, 5, 5, 8)]
    >>> bm.offset
    3
    >>> list(bm.assign(8))
    [BitField(0, -3, 0, 5), BitField(1, 5, 5, 8)]
    >>> bm.offset
    11
    >>> list(bm.assign(8))
    [BitField(1, -3, 0, 5), BitField(2, 5, 5, 8)]
    >>> bm.offset
    19
    >>> list(bm.assign(16))
    [BitField(2, -11, 0, 5), BitField(3, -3, 0, 8), BitField(4, 5, 5, 8)]
    >>> bm.offset
    35
    >>> bm.align(8)
    >>> bm.offset
    40
    >>> bm.move(56)
    >>> bm.offset
    56
    >>> bm.skip(3)
    >>> bm.offset
    59
    """

    offset: int

    def __init__(self):
        self.offset = 0

    def align(self, bits: int):
        assert bits & (bits - 1) == 0, "align needs to be power of 2 bits"
        self.offset = ((self.offset - 1) | (bits - 1)) + 1

    def move(self, offset: int):
        assert offset >= self.offset, "Can't move back"
        self.offset = offset

    def skip(self, bits: int):
        self.offset += bits

    def assign(self, bits: int):
        """
        Assign bits to the BitModel

        It returns a generator that generates BitField
        - Byte number in the struct
        - Number of bits to shift input number/fields to align with bits in the
          current byte in the struct
        - Start bit number within byte, inclusive, matching mask (1<<num)
        - End bit number within byte, exclusive, matching mask (1<<num)

        Matching bitmask for byte is (1<<start) - (1<<end)
        """
        start_byte = self.offset // 8
        end_byte = ((self.offset + bits - 1) // 8) + 1
        input_cur_bit = bits
        for i, byte in enumerate(range(start_byte, end_byte)):
            start_bib = clamp(self.offset - byte * 8, 0, 8)
            end_bib = clamp(self.offset + bits - byte * 8, 0, 8)
            bits_in_byte = end_bib - start_bib
            yield BitField(
                byte, 8 - start_bib - input_cur_bit, 8 - end_bib, 8 - start_bib
            )
            input_cur_bit -= bits_in_byte
        self.offset += bits


GENERATE_OPTIONS = {"length", "struct", "pack", "unpack", "set", "get", "log"}
GENERATE_FIELD_OPTIONS = {"set", "get"}


def merge_generate(
    inherited: Set[str], raw: List[str], allowed: Set[str], where: str
) -> Set[str]:
    """
    Apply a generate list on top of inherited options. "-option" removes it.

    >>> sorted(merge_generate({"pack", "log"}, ["-log", "set"], GENERATE_OPTIONS, ""))
    ['pack', 'set']
    >>> merge_generate(set(), ["pakc"], GENERATE_OPTIONS, "x")
    Traceback (most recent call last):
    ...
    ValueError: x: unknown generate option 'pakc'
    """
    result = set(inherited)
    for opt in raw:
        name = opt.removeprefix("-")
        if name not in allowed:
            raise ValueError(f"{where}: unknown generate option '{opt}'")
        if opt.startswith("-"):
            result.discard(name)
        else:
            result.add(name)
    return result


class StructField:
    GET_IS_UNPACK: bool = False
    PACKED_BY_STMTS: bool = False

    name: str
    bits: int
    generate: Set[str]
    parts: List[BitField]

    def __init__(
        self,
        raw: Dict[str, Any],
        bits: int,
        parts: List[BitField],
        generate: Set[str],
    ) -> None:
        self.name = raw["name"]
        self.bits = bits
        self.parts = parts
        self.generate = generate

    @property
    def c_type(self):
        raise NotImplementedError()

    @property
    def c_formatting(self) -> None | str:
        return None

    @property
    def c_var(self):
        return f"{self.c_type} {self.name}"

    def c_pack(self, srcvar: str) -> Iterable[Tuple[int, str, int]]:
        raise NotImplementedError()

    def c_pack_stmts(self, dstvar: str, srcvar: str) -> Iterable[str]:
        """
        Extra statements for packing, for fields that can't be expressed per
        byte by c_pack()
        """
        return iter(())

    def c_unpack(self, dstvar: str, srcvar: str) -> Iterable[str]:
        raise NotImplementedError()


class StructFieldUint(StructField):
    def __init__(
        self,
        raw: Dict[str, Any],
        bits: int,
        parts: List[BitField],
        generate: Set[str],
    ) -> None:
        super().__init__(raw, bits, parts, generate)

    @property
    def c_type(self):
        if self.bits <= 8:
            return "uint8_t"
        if self.bits <= 16:
            return "uint16_t"
        if self.bits <= 32:
            return "uint32_t"
        if self.bits <= 64:
            return "uint64_t"
        raise ValueError("Invalid bit length")

    @property
    def c_formatting(self) -> None | str:
        if self.bits <= 8:
            return '"0x%02" PRIx8'
        if self.bits <= 16:
            return '"0x%04" PRIx16'
        if self.bits <= 32:
            return '"0x%08" PRIx32'
        if self.bits <= 64:
            return '"0x%016" PRIx64'
        raise ValueError("Invalid bit length")

    @property
    def _mask(self):
        return hex((1 << (self.bits)) - 1)

    def c_pack(self, srcvar: str) -> Iterable[Tuple[int, str, int]]:
        for bf in self.parts:
            yield bf.byte_idx, f"({srcvar} {bf.shift_pack})", bf.mask

    def c_unpack(self, dstvar: str, srcvar: str) -> Iterable[str]:
        prefix = f"{dstvar} ="
        for i, bf in enumerate(self.parts):
            suffix = ";" if i == (len(self.parts) - 1) else ""
            yield f"{prefix} ((({self.c_type}){srcvar}[{bf.byte_idx}] & 0x{bf.mask:02x}) {bf.shift_unpack}){suffix}"
            prefix = " " * (len(prefix) - 1) + "|"


class StructFieldString(StructField):
    GET_IS_UNPACK = True
    PACKED_BY_STMTS = True

    def __init__(
        self,
        raw: Dict[str, Any],
        bits: int,
        parts: List[BitField],
        generate: Set[str],
    ) -> None:
        super().__init__(raw, bits, parts, generate)
        for part in parts:
            assert part.is_full_byte(), "String needs to be byte aligned"

    @property
    def c_type(self):
        return "char *"

    @property
    def c_formatting(self) -> None | str:
        return '"%s"'

    @property
    def c_var(self):
        # One extra byte, so the C side is always NUL terminated
        return f"char {self.name}[{self.bits//8 + 1}]"

    def c_pack(self, srcvar: str) -> Iterable[Tuple[int, str, int]]:
        # Packed by c_pack_stmts() instead, as it needs to stop at NUL
        return iter(())

    def c_pack_stmts(self, dstvar: str, srcvar: str) -> Iterable[str]:
        """
        Copy up to NUL, and zero-pad the rest, so no bytes after the string
        leak onto the wire.
        """
        length = self.bits // 8
        offset = self.parts[0].byte_idx
        yield "{"
        yield "  int i;"
        yield f"  for (i = 0; i < {length} && {srcvar}[i] != '\\0'; i++)"
        yield f"    {dstvar}[{offset} + i] = {srcvar}[i];"
        yield f"  for (; i < {length}; i++)"
        yield f"    {dstvar}[{offset} + i] = 0;"
        yield "}"

    def c_unpack(self, dstvar: str, srcvar: str) -> Iterable[str]:
        for i, bf in enumerate(self.parts):
            yield f"{dstvar}[{i}] = {srcvar}[{bf.byte_idx}];"
        yield f"{dstvar}[{len(self.parts)}] = '\\0';"


class StructFieldBytes(StructField):
    GET_IS_UNPACK = True

    def __init__(
        self,
        raw: Dict[str, Any],
        bits: int,
        parts: List[BitField],
        generate: Set[str],
    ) -> None:
        super().__init__(raw, bits, parts, generate)
        for part in parts:
            assert part.is_full_byte(), "Byte fields needs to be byte aligned"

    @property
    def c_type(self):
        return "uint8_t *"

    @property
    def c_var(self):
        return f"uint8_t {self.name}[{self.bits//8}]"

    def c_pack(self, srcvar: str) -> Iterable[Tuple[int, str, int]]:
        for i, bf in enumerate(self.parts):
            yield bf.byte_idx, f"{srcvar}[{i}]", bf.mask

    def c_unpack(self, dstvar: str, srcvar: str) -> Iterable[str]:
        for i, bf in enumerate(self.parts):
            yield f"{dstvar}[{i}] = {srcvar}[{bf.byte_idx}];"


FIELDTYPES: Dict[str, Type[StructField]] = {
    "uint": StructFieldUint,
    "string": StructFieldString,
    "bytes": StructFieldBytes,
}


class StructDef:
    name: str
    fields: List[StructField]
    generate: Set[str]
    length: int

    def __init__(self, raw: Any, def_generate: Set[str]) -> None:
        self.name = raw["name"]
        self.generate = merge_generate(
            def_generate,
            raw.get("generate", []),
            GENERATE_OPTIONS,
            f"struct {self.name}",
        )
        self.fields = []

        bm = BitModel()

        for raw_field in raw["field"]:
            where = f"struct {self.name}, field {raw_field.get('name', '(pad)')}"
            if raw_field["type"] == "pad":
                self._pad(bm, raw_field, where)
                continue

            size_keys = [k for k in ("bits", "bytes") if k in raw_field]
            if len(size_keys) != 1:
                raise ValueError(f"{where}: needs exactly one of bits/bytes")
            if "bytes" in raw_field:
                bits = raw_field["bytes"] * 8
                align = 8
            else:
                bits = raw_field["bits"]
                align = 1

            if raw_field["type"] not in FIELDTYPES:
                raise ValueError(f"{where}: unknown type '{raw_field['type']}'")

            bm.align(align)
            field_bytes = list(bm.assign(bits))
            field_generate = merge_generate(
                self.generate,
                raw_field.get("generate", []),
                GENERATE_FIELD_OPTIONS,
                where,
            )

            self.fields.append(
                FIELDTYPES[raw_field["type"]](
                    raw_field, bits, field_bytes, field_generate
                )
            )
        bm.align(8)
        self.length = bm.offset // 8

    PAD_KEYS = ["bits", "bytes", "align_bits", "align_bytes", "start_bits", "start_bytes"]

    @classmethod
    def _pad(cls, bm: BitModel, raw_field: Dict[str, Any], where: str) -> None:
        keys = [k for k in cls.PAD_KEYS if k in raw_field]
        if len(keys) != 1:
            raise ValueError(
                f"{where}: pad needs exactly one of {', '.join(cls.PAD_KEYS)}"
            )
        key = keys[0]
        value = raw_field[key]
        if key == "bits":
            bm.skip(value)
        elif key == "bytes":
            bm.align(8)
            bm.skip(value * 8)
        elif key == "align_bits":
            bm.align(value)
        elif key == "align_bytes":
            bm.align(value * 8)
        elif key == "start_bits":
            bm.move(value)
        elif key == "start_bytes":
            bm.move(value * 8)


class StructFileDef:
    structs: List[StructDef]
    generate: Set[str]
    includes: List[str]
    logfunc: str

    def __init__(self, fp: BinaryIO) -> None:
        raw = tomllib.load(fp)
        self.generate = merge_generate(
            set(), raw.get("generate", []), GENERATE_OPTIONS, "file"
        )
        self.logfunc = raw.get("logfunc", "log_println")
        self.includes = raw.get("includes", [])
        self.structs = [
            StructDef(struct_raw, self.generate)
            for name, struct_raw in raw["struct"].items()
        ]


def write_struct(struct: StructDef) -> Iterable[str]:
    yield f"typedef struct {struct.name}_t {{"
    for field in struct.fields:
        yield f"  {field.c_var};"
    yield f"}} {struct.name}_t;"
    yield ""
    yield ""


def write_length(struct: StructDef) -> Iterable[str]:
    yield f"#define {struct.name.upper()}_LEN {struct.length}"


def _and_mask(mask: int) -> str:
    return f" & 0x{mask:02x}"


def write_pack(struct: StructDef) -> Iterable[str]:
    setss: List[List[Tuple[str, int]]] = [[] for _ in range(struct.length)]
    stmt_bytes: Set[int] = set()

    for field in struct.fields:
        for byte_idx, setter, mask in field.c_pack(f"src->{field.name}"):
            setss[byte_idx].append((setter, mask))
        if field.PACKED_BY_STMTS:
            stmt_bytes.update(bf.byte_idx for bf in field.parts)

    yield "static inline int"
    yield f"{struct.name}_pack("
    yield "  uint8_t *dst,"
    yield "  int dstlen,"
    yield f"  const {struct.name}_t *src"
    yield ") {"
    yield f"  if(dstlen < {struct.length})"
    yield "    return -1;"
    for i, sets in enumerate(setss):
        if i in stmt_bytes:
            continue
        if len(sets) == 0:
            sets = [("0", 0xFF)]
        yield f"  dst[{i}] = " + " | ".join(
            f"({setter}{_and_mask(mask)})" for setter, mask in sets
        ) + ";"
    for field in struct.fields:
        yield from indent(field.c_pack_stmts("dst", f"src->{field.name}"))
    yield f"  return {struct.length};"
    yield "}"
    yield ""
    yield ""


def write_unpack(struct: StructDef) -> Iterable[str]:
    yield "static inline int"
    yield f"{struct.name}_unpack("
    yield f"  {struct.name}_t *dst,"
    yield "  const uint8_t *src,"
    yield "  int srclen"
    yield ") {"
    yield f"  if(srclen < {struct.length})"
    yield "    return -1;"
    for field in struct.fields:
        yield from indent(field.c_unpack(f"dst->{field.name}", "src"))
    yield f"  return {struct.length};"
    yield "}"
    yield ""
    yield ""


def write_set_field(struct: StructDef, field: StructField) -> Iterable[str]:
    yield "static inline void"
    yield f"{struct.name}_set_{field.name} ("
    yield "  uint8_t *dst,"
    yield f"  const {field.c_type} src"
    yield ") {"
    for byte_idx, setter, mask in field.c_pack("src"):
        if mask == 0xFF:
            yield f"  dst[{byte_idx}] = {setter};"
        else:
            yield f"  dst[{byte_idx}] = (dst[{byte_idx}]{_and_mask(0xff ^ mask)}) | (({setter}){_and_mask(mask)});"
    yield from indent(field.c_pack_stmts("dst", "src"))
    yield "}"
    yield ""
    yield ""


def write_get_return_field(struct: StructDef, field: StructField) -> Iterable[str]:
    yield f"static inline {field.c_type}"
    yield f"{struct.name}_get_{field.name} ("
    yield f"  const uint8_t *src"
    yield ") {"
    yield f"  {field.c_type} ret;"
    yield from indent(field.c_unpack("ret", "src"))
    yield "  return ret;"
    yield "}"
    yield ""
    yield ""


def write_get_unpack_field(struct: StructDef, field: StructField) -> Iterable[str]:
    yield f"static inline void"
    yield f"{struct.name}_get_{field.name} ("
    yield f"  {field.c_type} dst,"
    yield f"  const uint8_t *src"
    yield ") {"
    yield from indent(field.c_unpack("dst", "src"))
    yield "}"
    yield ""
    yield ""


def write_set(struct: StructDef) -> Iterable[str]:
    for field in struct.fields:
        if "set" in field.generate:
            yield from write_set_field(struct, field)


def write_get(struct: StructDef) -> Iterable[str]:
    for field in struct.fields:
        if "get" in field.generate:
            if field.GET_IS_UNPACK:
                yield from write_get_unpack_field(struct, field)
            else:
                yield from write_get_return_field(struct, field)


def write_log(struct: StructDef, logfunc: str) -> Iterable[str]:
    yield "static inline void"
    yield f"{struct.name}_log("
    yield f"  const {struct.name}_t *str"
    yield ") {"
    for field in struct.fields:
        if field.c_formatting is not None:
            yield f'  {logfunc}("%-10s = " {field.c_formatting}, "{field.name}", str->{field.name});'
    yield "}"
    yield ""
    yield ""


def write_header_header(stfile: StructFileDef) -> Iterable[str]:
    yield "#pragma once"
    yield ""
    yield "#include <stdint.h>"
    yield "#include <stdbool.h>"
    if any("log" in st.generate for st in stfile.structs):
        yield "#include <inttypes.h>"
    for include in stfile.includes:
        yield f'#include "{include}"'
    yield ""


def gen_cheader(stfile: StructFileDef) -> Iterable[str]:
    yield from write_header_header(stfile)

    any_length = False
    for st in stfile.structs:
        if "length" in st.generate:
            yield from write_length(st)
            any_length = True

    if any_length:
        yield ""

    for st in stfile.structs:
        if "struct" in st.generate:
            yield from write_struct(st)

    for st in stfile.structs:
        if "pack" in st.generate:
            yield from write_pack(st)
        if "unpack" in st.generate:
            yield from write_unpack(st)
        yield from write_set(st)
        yield from write_get(st)

    for st in stfile.structs:
        if "log" in st.generate:
            yield from write_log(st, stfile.logfunc)


def arguments() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="Struct packer",
        usage="Generate packing and unpacking functions for C structs",
    )

    parser.add_argument(
        "-i",
        "--input",
        required=True,
        metavar="INPUT",
        type=argparse.FileType("rb"),
        help="Input file describing the struct an how it's packed. As toml",
    )
    parser.add_argument(
        "-o",
        "--output",
        metavar="OUTPUT",
        help="Output C header file for packing and unpacking. Default: stdout",
    )

    return parser


if __name__ == "__main__":
    # Always run a self-check
    res = doctest.testmod()
    if res.failed:
        print("Self-test failed, exiting", file=sys.stderr)
        sys.exit(1)

    args = arguments().parse_args()

    try:
        stfile = StructFileDef(args.input)
        header = "".join(line + "\n" for line in gen_cheader(stfile))
    except Exception:
        print(f"Structpack error in {args.input.name}", file=sys.stderr)
        # Don't leave a stale header behind for the build to pick up
        if args.output is not None and os.path.exists(args.output):
            os.unlink(args.output)
        raise

    if args.output is None:
        sys.stdout.write(header)
    else:
        with open(args.output, "w") as fp:
            fp.write(header)
