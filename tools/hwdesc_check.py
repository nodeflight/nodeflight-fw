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

"""Compares the hardware descriptions of the STM32 families with embassy's stm32-data.

    python3 -I tools/hwdesc_check.py [--data <dir>] [--chip <name>]... [<family.nfchip>...]

The data is the generated chip data of https://github.com/embassy-rs/stm32-data-generated,
`data/chips/<part>.json`. Without `--data`, a shallow, sparse checkout of the
part files of the checked chips is made or updated in
~/.cache/nodeflight/stm32-data-generated. The descriptions stay the reference:
the script only lists differences and never writes a description.

Exit status: 0 without differences, 1 with differences, 2 on usage, data or
fetch errors. The output format, what is compared and what is ignored are
specified in docs/hardware_descriptions.md, section "Checking against
stm32-data".
"""

from __future__ import annotations

import argparse
import enum
import fnmatch
import glob
import json
import os
import re
import subprocess
import sys
from dataclasses import dataclass, field
from typing import Dict, Iterable, List, Mapping, Sequence, Set, Tuple, Union

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO, "builddef", "lib", "hwdesc"))
import hwdesc  # noqa: E402  (puts builddef/lib and builddef/lib/moddesc on the path)
import moddesc  # noqa: E402
from kdl import KdlError, parse_kdl  # noqa: E402

DATA_URL = "https://github.com/embassy-rs/stm32-data-generated.git"
DATA_BRANCH = "main"
CACHE_DIR = os.path.join(os.path.expanduser("~"), ".cache", "nodeflight", "stm32-data-generated")
CHIPS_DIR = os.path.join("data", "chips")
DEFAULT_FAMILIES = os.path.join(REPO, "src", "target", "stm32f", "*", "*.nfchip")
PERIPHERAL_TYPES = os.path.join(REPO, "src", "**", "*.nfperiph")
# Platforms name their peripheral types independently: those of another platform are not of an STM32 target
PLATFORM_FILES = os.path.join(REPO, "src", "target", "*")
STM32_FILES = os.path.join(REPO, "src", "target", "stm32f*")

EXIT_CLEAN = 0
EXIT_DIFFERENT = 1
EXIT_ERROR = 2


class CheckError(Exception):
    """A failure that prevents the comparison: usage, data or fetch."""

    def __init__(self, message: str):
        super().__init__(f"[check error]: {message}")


# ---------------------------------------------------------------------------
# Map of the peripheral types to the data
# ---------------------------------------------------------------------------

@dataclass(frozen=True)
class PinArg:
    """A pin argument: the signals whose pins it takes. `complementary` lists the signals of the complementary
    outputs CHxN of a timer channel, the options with complementary=#true."""

    signals: Tuple[str, ...]
    complementary: Tuple[str, ...] = ()


@dataclass(frozen=True)
class DmaArg:
    """A DMA argument: the signal whose DMA requests it takes."""

    signal: str


@dataclass(frozen=True)
class NoDmaArg:
    """A DMA argument that takes `dma_none` only, because the driver uses no DMA for it: the data gives it no option."""


ArgMap = Union[PinArg, DmaArg, NoDmaArg]


@dataclass(frozen=True)
class TypeMap:
    """A peripheral type of the firmware and its counterpart in the data.

    `tag` and `peripherals` are templates. Fields that the peripheral name holds, as {n} of USART{n}, come from
    the name; the other fields of the tag, as {c} of tim{n}_ch{c}, from the signals of the peripheral that the
    arguments take. A data peripheral makes one instance per value of those fields."""

    ptype: str
    tag: str
    peripherals: Tuple[str, ...]
    args: Mapping[str, ArgMap]


# The peripheral types with tagged instances. Extend this table for a new type; every argument of a type needs
# its entry, the script stops otherwise. TIM6 and TIM7 have no channel signals and so make no timer instance.
TYPE_MAP: Tuple[TypeMap, ...] = (
    TypeMap("uart", tag="uart{n}", peripherals=("USART{n}", "UART{n}"), args={
        "pin_tx": PinArg(("TX",)),
        "pin_rx": PinArg(("RX",)),
        "dma_tx": DmaArg("TX"),
        "dma_rx": NoDmaArg(),
    }),
    TypeMap("spi", tag="spi{n}", peripherals=("SPI{n}",), args={
        "pin_sck": PinArg(("SCK",)),
        "pin_mosi": PinArg(("MOSI",)),
        "pin_miso": PinArg(("MISO",)),
        "dma_tx": DmaArg("TX"),
        "dma_rx": DmaArg("RX"),
    }),
    TypeMap("timer", tag="tim{n}_ch{c}", peripherals=("TIM{n}",), args={
        "pin": PinArg(("CH{c}",), complementary=("CH{c}N",)),
        "dma": DmaArg("CH{c}"),
    }),
    TypeMap("usb_vcp", tag="usb_vcp", peripherals=("USB_OTG_FS",), args={}),
)

# Instances without a data peripheral: usb_vcp2 is a second CDC interface on the USB_OTG_FS of usb_vcp
EXTRA_TAGS: Tuple[str, ...] = ("usb_vcp2",)

# Types with one instance per pin of a port (a pin group): compared by port, against the ports of the data
PORT_GROUP_TYPES: Tuple[str, ...] = ("gpio",)


@dataclass(frozen=True)
class KnownDataError:
    """A difference that an error of the data causes, confirmed against ST's documents: the line `line` under the
    instance `tag`, or under `ports`, of each chip of `chips`, as the report writes it. The check reports it as information, with
    `reason`, so that a correct description checks clean."""

    chips: Tuple[str, ...]
    tag: str
    line: str
    reason: str


# The F74x selects 8 DMA channels, CHSEL[2:0] (RM0385 rev 9, 8.5.5, page 251). The data of the F745 and F746 lists
# the channel 9 requests of SPI2 and SPI4 of the F76x map (RM0410 rev 5, tables 27-28, pages 252-253), which the
# request map of the F74x lacks (RM0385 rev 9, tables 25-26, pages 230-231).
_F74X = ("stm32f745xg", "stm32f746xg")
# The data has no F745 in the 208- and 216-pin packages, which DS10916 rev 5, table 2, page 16, lists
_F74X_CHANNEL_9 = "F74x has DMA channels 0-7 only, RM0385 rev 9 pages 230, 251"
KNOWN_DATA_ERRORS: Tuple[KnownDataError, ...] = (
    KnownDataError(("stm32f745xg",), "ports", "- port i: pins 12-15",
                   "STM32F745Bx and STM32F745Nx have them, DS10916 rev 5 page 16"),
    KnownDataError(_F74X, "spi2", "+ dma_tx dma_1_6 channel=9", _F74X_CHANNEL_9),
    KnownDataError(_F74X, "spi2", "+ dma_rx dma_1_1 channel=9", _F74X_CHANNEL_9),
    KnownDataError(_F74X, "spi4", "+ dma_tx dma_2_2 channel=9", _F74X_CHANNEL_9),
)

# Data peripherals that are resource kinds, not instances: never listed as ignored
RESOURCE_PERIPHERALS = re.compile(r"GPIO[A-Z]|DMA[0-9]+")

_FIELD_RE = re.compile(r"\{([a-z]+)\}")


def _template_re(template: str, known: Mapping[str, str]) -> re.Pattern:
    """Returns the regex of a template: known fields by their value, the others as named integer groups."""
    out = []
    pos = 0
    for m in _FIELD_RE.finditer(template):
        out.append(re.escape(template[pos:m.start()]))
        name = m.group(1)
        out.append(re.escape(known[name]) if name in known else f"(?P<{name}>[0-9]+)")
        pos = m.end()
    out.append(re.escape(template[pos:]))
    return re.compile("".join(out))


def _fields(template: str) -> Set[str]:
    return set(_FIELD_RE.findall(template))


def validate_type_map(types: Mapping[str, hwdesc.PpType], used: Iterable[str]) -> None:
    """Checks that every used peripheral type has a map whose arguments and kinds are those of the type."""
    maps = {m.ptype: m for m in TYPE_MAP}
    for ptype in sorted(set(used)):
        if ptype in PORT_GROUP_TYPES:
            continue
        tmap = maps.get(ptype)
        if tmap is None:
            raise CheckError(f"Missing map of peripheral type {ptype}, expected an entry in TYPE_MAP")
        args = {item.sig[0]: item.sig[1] for item in types[ptype].decl.args}
        for arg in sorted(set(args) | set(tmap.args)):
            if arg not in tmap.args:
                raise CheckError(f"Missing map of arg {arg} of type {ptype} in TYPE_MAP")
            if arg not in args:
                raise CheckError(f"Unknown arg {arg} of type {ptype} in TYPE_MAP")
            expected = (PinArg,) if args[arg] == "pin" else (DmaArg, NoDmaArg)
            if not isinstance(tmap.args[arg], expected):
                names = " or ".join(c.__name__ for c in expected)
                raise CheckError(f"Invalid map of arg {arg} of type {ptype}, expected {names}")


# ---------------------------------------------------------------------------
# Options: the common model of the description and the data
# ---------------------------------------------------------------------------

@dataclass(frozen=True, order=True)
class PinOption:
    """A pin that an argument accepts, with its alternate function; `complementary` for the output CHxN of a
    timer channel."""

    arg: str
    port: str
    number: int
    af: int
    complementary: bool

    @property
    def resource(self) -> str:
        return f"pin_{self.port}{self.number:02d}"

    def __str__(self) -> str:
        flag = " complementary=#true" if self.complementary else ""
        return f"{self.arg} {self.resource} af={self.af}{flag}"


@dataclass(frozen=True, order=True)
class DmaOption:
    """A DMA stream that an argument accepts, with its request channel."""

    arg: str
    controller: int
    stream: int
    channel: int

    @property
    def resource(self) -> str:
        return f"dma_{self.controller}_{self.stream}"

    def __str__(self) -> str:
        return f"{self.arg} {self.resource} channel={self.channel}"


Option = Union[PinOption, DmaOption]


@dataclass(frozen=True)
class Layout:
    """A memory layout: the flash origin and its sectors in address order, and the RAM as merged address ranges."""

    flash_origin: int
    sectors: Tuple[int, ...]
    ram: Tuple[Tuple[int, int], ...]


def merge_ranges(ranges: Iterable[Tuple[int, int]]) -> Tuple[Tuple[int, int], ...]:
    """Returns the ranges (start, end) sorted, with overlapping and adjacent ranges merged."""
    out: List[Tuple[int, int]] = []
    for start, end in sorted(ranges):
        if out and start <= out[-1][1]:
            out[-1] = (out[-1][0], max(out[-1][1], end))
        else:
            out.append((start, end))
    return tuple(out)


def subtract_ranges(a: Sequence[Tuple[int, int]], b: Sequence[Tuple[int, int]]) -> List[Tuple[int, int]]:
    """Returns the parts of the merged ranges a that no range of b covers."""
    out = []
    for start, end in a:
        pos = start
        for bs, be in b:
            if be <= pos or bs >= end:
                continue
            if bs > pos:
                out.append((pos, bs))
            pos = max(pos, be)
        if pos < end:
            out.append((pos, end))
    return out


def format_sectors(sectors: Sequence[int]) -> str:
    """Formats sector sizes as the `sectors` property of a flash node: `16K*4 64K 128K*3`."""
    runs: List[List[int]] = []
    for size in sectors:
        if runs and runs[-1][0] == size:
            runs[-1][1] += 1
        else:
            runs.append([size, 1])
    return " ".join(hwdesc.format_size(s) + (f"*{n}" if n > 1 else "") for s, n in runs)


def format_numbers(numbers: Iterable[int]) -> str:
    """Formats pin numbers as ranges: `00-07 10`."""
    out: List[str] = []
    run: List[int] = []
    for n in sorted(numbers):
        if run and n == run[-1] + 1:
            run.append(n)
            continue
        if run:
            out.append(f"{run[0]:02d}" + (f"-{run[-1]:02d}" if len(run) > 1 else ""))
        run = [n]
    if run:
        out.append(f"{run[0]:02d}" + (f"-{run[-1]:02d}" if len(run) > 1 else ""))
    return " ".join(out)


# ---------------------------------------------------------------------------
# The data of a chip
# ---------------------------------------------------------------------------

@dataclass(frozen=True)
class DataPin:
    """A pin of a peripheral signal in the data, on an alternate function."""

    port: str
    number: int
    signal: str
    af: int


@dataclass(frozen=True)
class DataDma:
    """A DMA request of a peripheral signal in the data."""

    signal: str
    controller: int
    stream: int
    channel: int


@dataclass
class DataPeripheral:
    """A peripheral of the data: the pins and DMA requests of its signals."""

    name: str
    pins: Set[DataPin] = field(default_factory=set)
    dmas: Set[DataDma] = field(default_factory=set)

    @property
    def signals(self) -> Set[str]:
        return {p.signal for p in self.pins} | {d.signal for d in self.dmas}


@dataclass
class DataChip:
    """The union of the data of the parts of a chip, over all their packages."""

    parts: List[str]
    # Port letter to the pin numbers of the port that some part has
    ports: Dict[str, Set[int]]
    # Resource names dma_<controller>_<stream> of the DMA streams
    dma_streams: Set[str]
    peripherals: Dict[str, DataPeripheral]
    # The distinct memory layouts of the parts, in the order of the data; the first is the default (single bank)
    layouts: List[Layout]


_DATA_PIN_RE = re.compile(r"P([A-Z])([0-9]+)")
_DATA_DMA_RE = re.compile(r"DMA([0-9]+)_CH([0-9]+)")


def _data_pin(part: str, name: str) -> Tuple[str, int]:
    m = _DATA_PIN_RE.fullmatch(name)
    if m is None:
        raise CheckError(f"Invalid pin {name!r} in data of {part}, expected P<port><number>")
    return m.group(1).lower(), int(m.group(2))


def _data_layout(part: str, regions: Sequence[Mapping]) -> Layout:
    # The flash banks are BANK_<b>_REGION_<r>; OTP and other flash areas are not program flash
    flash = sorted((r for r in regions if r.get("kind") == "flash" and str(r.get("name", "")).startswith("BANK_")),
                   key=lambda r: r["address"])
    if not flash:
        raise CheckError(f"Missing flash banks in memory of {part}")
    sectors: List[int] = []
    for region in flash:
        erase = region.get("settings", {}).get("erase_size", 0)
        if erase <= 0 or region["size"] % erase:
            raise CheckError(f"Invalid erase_size of {region['name']} in data of {part}")
        sectors += [erase] * (region["size"] // erase)
    ram = merge_ranges((r["address"], r["address"] + r["size"]) for r in regions if r.get("kind") == "ram")
    return Layout(flash[0]["address"], tuple(sectors), ram)


def data_chip(parts: Mapping[str, Mapping]) -> DataChip:
    """Builds the data of a chip from the JSON documents of its parts, by part name."""
    chip = DataChip(sorted(parts), {}, set(), {}, [])
    for part in chip.parts:
        doc = parts[part]
        try:
            core = doc["cores"][0]
            for pin in core["pins"]:
                m = _DATA_PIN_RE.fullmatch(pin["name"])
                # Pins outside the GPIO ports (none on the F series) have no pin resource
                if m is not None:
                    chip.ports.setdefault(m.group(1).lower(), set()).add(int(m.group(2)))
            for channel in core.get("dma_channels", []):
                m = _DATA_DMA_RE.fullmatch(channel["name"])
                if m is not None:
                    chip.dma_streams.add(f"dma_{int(m.group(1))}_{int(m.group(2))}")
            for per in core["peripherals"]:
                dp = chip.peripherals.setdefault(per["name"], DataPeripheral(per["name"]))
                for pin in per.get("pins") or []:
                    # A pin without af is an additional function (VBUS, analog): the drivers set no alternate
                    # function for it
                    if "af" not in pin:
                        continue
                    port, number = _data_pin(part, pin["pin"])
                    dp.pins.add(DataPin(port, number, pin["signal"], pin["af"]))
                for dma in per.get("dma_channels") or []:
                    m = _DATA_DMA_RE.fullmatch(dma.get("channel", ""))
                    if m is None or "request" not in dma:
                        raise CheckError(f"Invalid DMA request {dma} of {per['name']} in data of {part}, "
                                         f"expected channel DMA<n>_CH<n> and request")
                    dp.dmas.add(DataDma(dma["signal"], int(m.group(1)), int(m.group(2)), dma["request"]))
            for regions in doc["memory"]:
                layout = _data_layout(part, regions)
                if layout not in chip.layouts:
                    chip.layouts.append(layout)
        except (KeyError, IndexError, TypeError) as e:
            raise CheckError(f"Invalid data of {part}: missing or malformed {e}") from None
    return chip


@dataclass(frozen=True)
class DataInstance:
    """An instance of a firmware type that the data implies: the peripheral and the values of the tag fields."""

    tmap: TypeMap
    peripheral: DataPeripheral
    fields: Tuple[Tuple[str, str], ...]

    @property
    def tag(self) -> str:
        return self.tmap.tag.format(**dict(self.fields))

    def options(self) -> Set[Option]:
        """Returns the options that the data gives the arguments of the instance."""
        values = dict(self.fields)
        out: Set[Option] = set()
        for arg, amap in self.tmap.args.items():
            if isinstance(amap, PinArg):
                plain = {s.format(**values) for s in amap.signals}
                compl = {s.format(**values) for s in amap.complementary}
                for pin in self.peripheral.pins:
                    if pin.signal in plain or pin.signal in compl:
                        out.add(PinOption(arg, pin.port, pin.number, pin.af, pin.signal in compl))
            elif isinstance(amap, DmaArg):
                signal = amap.signal.format(**values)
                for dma in self.peripheral.dmas:
                    if dma.signal == signal:
                        out.add(DmaOption(arg, dma.controller, dma.stream, dma.channel))
        return out


def _signal_templates(tmap: TypeMap) -> List[str]:
    out: List[str] = []
    for amap in tmap.args.values():
        if isinstance(amap, PinArg):
            out += amap.signals + amap.complementary
        elif isinstance(amap, DmaArg):
            out.append(amap.signal)
    return out


def data_instances(chip: DataChip) -> Tuple[Dict[str, DataInstance], List[str], List[str]]:
    """Returns the instances of the firmware types in the data by tag, the peripherals of a mapped type without
    instances (TIM6, TIM7), and the peripherals that no type maps."""
    instances: Dict[str, DataInstance] = {}
    empty: List[str] = []
    ignored: List[str] = []
    for name in sorted(chip.peripherals):
        per = chip.peripherals[name]
        matched = False
        for tmap in TYPE_MAP:
            for template in tmap.peripherals:
                m = _template_re(template, {}).fullmatch(name)
                if m is None:
                    continue
                matched = True
                known = {k: str(int(v)) for k, v in m.groupdict().items()}
                found = _instances_of(tmap, per, known)
                for inst in found:
                    instances[inst.tag] = inst
                if not found:
                    empty.append(name)
        if not matched and not RESOURCE_PERIPHERALS.fullmatch(name):
            ignored.append(name)
    return instances, empty, ignored


def _instances_of(tmap: TypeMap, per: DataPeripheral, known: Dict[str, str]) -> List[DataInstance]:
    missing = _fields(tmap.tag) - set(known)
    if not missing:
        return [DataInstance(tmap, per, tuple(sorted(known.items())))]
    values: Set[Tuple[Tuple[str, str], ...]] = set()
    for template in _signal_templates(tmap):
        if not missing <= _fields(template):
            continue
        regex = _template_re(template, known)
        for signal in per.signals:
            m = regex.fullmatch(signal)
            if m is not None:
                found = dict(known)
                found.update({k: str(int(v)) for k, v in m.groupdict().items()})
                values.add(tuple(sorted(found.items())))
    return [DataInstance(tmap, per, v) for v in sorted(values)]


# ---------------------------------------------------------------------------
# Comparison
# ---------------------------------------------------------------------------

class Mark(enum.Enum):
    """The marker of a report line."""

    # In the description, not in the data
    EXTRA = "-"
    # In the data, not in the description
    MISSING = "+"
    # Information, not a difference
    INFO = "~"


@dataclass(frozen=True)
class Line:
    mark: Mark
    text: str

    def __str__(self) -> str:
        return f"{self.mark.value} {self.text}"


@dataclass(frozen=True)
class Group:
    """Lines under a heading: an instance, the ports or the memory."""

    title: str
    lines: Tuple[Line, ...]


Entry = Union[Line, Group]


@dataclass(frozen=True)
class ChipReport:
    chip: str
    source: str
    parts: Tuple[str, ...]
    entries: Tuple[Entry, ...]

    @property
    def differences(self) -> int:
        lines: List[Line] = []
        for entry in self.entries:
            lines += list(entry.lines) if isinstance(entry, Group) else [entry]
        return sum(1 for line in lines if line.mark is not Mark.INFO)


def kdl_options(instance: hwdesc.Instance, ptype: hwdesc.PpType) -> Set[Option]:
    """Returns the options of a described instance, without pin_none and dma_none."""
    out: Set[Option] = set()
    for option in instance.options:
        kind = ptype.arg_kind(option.arg)
        if option.resource == f"{kind}_none":
            continue
        # hwdesc has validated the resource names of the options
        if kind == "pin":
            port, number = option.resource[4], int(option.resource[5:])
            out.add(PinOption(option.arg, port, number, option.attr & ~hwdesc.ATTR_COMPLEMENTARY,
                              bool(option.attr & hwdesc.ATTR_COMPLEMENTARY)))
        else:
            controller, stream = option.resource.split("_")[1:]
            out.add(DmaOption(option.arg, int(controller), int(stream), option.attr))
    return out


def compare_options(kdl: Set[Option], data: Set[Option], arg_order: Sequence[str]) -> List[Line]:
    """Lists the differences of two option sets.

    A resource of an argument is a slot; the description holds one attribute per slot, the data may list
    several (DMA2 stream 6 takes TIM1_CH3 on channel 0 and on channel 6). A slot matches when the description's
    attribute is one of the data's."""
    slots: Dict[Tuple[str, str], Tuple[List[Option], List[Option]]] = {}
    for option in kdl:
        slots.setdefault((option.arg, option.resource), ([], []))[0].append(option)
    for option in data:
        slots.setdefault((option.arg, option.resource), ([], []))[1].append(option)
    order = {arg: i for i, arg in enumerate(arg_order)}
    out: List[Line] = []
    for key in sorted(slots, key=lambda k: (order.get(k[0], len(order)), k[0], k[1])):
        ours, theirs = slots[key]
        if set(ours) & set(theirs):
            continue
        out += [Line(Mark.EXTRA, str(o)) for o in sorted(ours)]
        out += [Line(Mark.MISSING, str(o)) for o in sorted(theirs)]
    return out


def _compare_ports(ours: Set[str], theirs: Set[str]) -> List[Line]:
    lines = [Line(Mark.EXTRA, f"port {p}") for p in sorted(ours - theirs)]
    lines += [Line(Mark.MISSING, f"port {p}") for p in sorted(theirs - ours)]
    return lines


def _compare_pins(ours: Mapping[str, Set[int]], theirs: Mapping[str, Set[int]]) -> List[Line]:
    """Lists the pins that only one side has, of the ports that both have."""
    lines: List[Line] = []
    for port in sorted(set(ours) & set(theirs)):
        for mark, pins in ((Mark.EXTRA, ours[port] - theirs[port]), (Mark.MISSING, theirs[port] - ours[port])):
            if pins:
                lines.append(Line(mark, f"port {port}: pins {format_numbers(pins)}"))
    return lines


def compare_layout(kdl: Layout, data: Layout) -> List[Line]:
    """Lists the differences of the flash and the RAM ranges of two layouts."""
    lines: List[Line] = []
    if (kdl.flash_origin, kdl.sectors) != (data.flash_origin, data.sectors):
        lines.append(Line(Mark.EXTRA, f"flash origin={kdl.flash_origin:#010x} sectors=\"{format_sectors(kdl.sectors)}\""))
        lines.append(Line(Mark.MISSING, f"flash origin={data.flash_origin:#010x} sectors=\"{format_sectors(data.sectors)}\""))
    for mark, a, b in ((Mark.EXTRA, kdl.ram, data.ram), (Mark.MISSING, data.ram, kdl.ram)):
        for start, end in subtract_ranges(a, b):
            lines.append(Line(mark, f"ram {start:#010x}-{end:#010x} ({hwdesc.format_size(end - start)})"))
    return lines


def kdl_layout(memory: hwdesc.MemoryMap) -> Layout:
    return Layout(memory.flash.origin, memory.flash.sectors,
                  merge_ranges((r.origin, r.end) for r in memory.rams))


def apply_known(lines: Sequence[Line], chip: str, tag: str, known: Sequence[KnownDataError]) -> List[Line]:
    """Returns the difference lines of an instance, or of `ports`, with the known data errors turned into information."""
    reasons = {k.line: k.reason for k in known if chip in k.chips and k.tag == tag}
    return [Line(Mark.INFO, f"{line}: known data error, {reasons[str(line)]}") if str(line) in reasons else line
            for line in lines]


def compare_chip(chip: hwdesc.Chip, source: str, types: Mapping[str, hwdesc.PpType], data: DataChip,
                 known: Sequence[KnownDataError] = KNOWN_DATA_ERRORS) -> ChipReport:
    """Compares a chip of a description with the data of its parts; the lines of `known` become information."""
    hw = chip.hardware
    entries: List[Entry] = []
    instances, empty, ignored = data_instances(data)

    # Ports and DMA streams: the resources of the chip
    kdl_ports: Dict[str, Set[int]] = {}
    for resource in hw.resources:
        if resource.kind == "pin" and resource.name != "pin_none":
            kdl_ports.setdefault(resource.name[4], set()).add(int(resource.name[5:]))
    lines = _compare_ports(set(kdl_ports), set(data.ports))
    lines += apply_known(_compare_pins(kdl_ports, data.ports), chip.name, "ports", known)
    if lines:
        entries.append(Group("ports", tuple(lines)))
    kdl_dma = {r.name for r in hw.resources if r.kind == "dma" and r.name != "dma_none"}
    lines = [Line(Mark.EXTRA, s) for s in sorted(kdl_dma - data.dma_streams)]
    lines += [Line(Mark.MISSING, s) for s in sorted(data.dma_streams - kdl_dma)]
    if lines:
        entries.append(Group("dma", tuple(lines)))

    # Pin groups: one instance per pin of the port, compared by port
    for group in PORT_GROUP_TYPES:
        group_ports = {i.options[0].resource[4] for i in hw.instances if i.ptype == group}
        if group_ports or group in types:
            lines = _compare_ports(group_ports, set(data.ports))
            if lines:
                entries.append(Group(group, tuple(lines)))

    # Tagged instances
    described: Set[str] = set()
    for inst in hw.instances:
        if inst.ptype in PORT_GROUP_TYPES or inst.tag in EXTRA_TAGS:
            continue
        described.add(inst.tag)
        found = instances.get(inst.tag)
        if found is None:
            entries.append(Line(Mark.EXTRA, f"{inst.tag}: not in data"))
            continue
        ptype = types[inst.ptype]
        order = [item.sig[0] for item in ptype.decl.args]
        lines = apply_known(compare_options(kdl_options(inst, ptype), found.options(), order), chip.name, inst.tag,
                            known)
        if lines:
            entries.append(Group(f"{inst.tag} {found.peripheral.name}", tuple(lines)))
    for tag in sorted(set(instances) - described, key=_natural):
        entries.append(Line(Mark.INFO, f"{tag} {instances[tag].peripheral.name}: not described"))
    # A known error that the data no longer has can leave the list
    reported = {(e.title.split()[0], line.text) for e in entries if isinstance(e, Group) for line in e.lines}
    for k in known:
        if chip.name in k.chips and (k.tag, f"{k.line}: known data error, {k.reason}") not in reported:
            entries.append(Line(Mark.INFO, f"{k.tag}: known data error not in data: {k.line}"))

    # Memory
    if isinstance(chip.memory, hwdesc.MemoryMap):
        layout = kdl_layout(chip.memory)
        if layout not in data.layouts:
            lines = compare_layout(layout, data.layouts[0])
            if len(data.layouts) > 1:
                lines.insert(0, Line(Mark.INFO, f"layout 1 of {len(data.layouts)} in the data, no layout matches"))
            entries.append(Group("memory", tuple(lines)))

    if empty:
        entries.append(Line(Mark.INFO, f"no instances: {' '.join(sorted(empty, key=_natural))}"))
    if ignored:
        entries.append(Line(Mark.INFO, f"ignored: {' '.join(sorted(ignored, key=_natural))}"))
    return ChipReport(chip.name, source, tuple(data.parts), tuple(entries))


def _natural(text: str) -> Tuple:
    """Returns a sort key that orders the numbers in a name by value: TIM2 before TIM10."""
    return tuple(int(t) if t.isdigit() else t for t in re.split(r"([0-9]+)", text))


def render(report: ChipReport) -> List[str]:
    """Formats the report of a chip: a heading, then one line per difference or note."""
    out = [f"chip {report.chip} ({report.source}): {' '.join(report.parts)}"]
    for entry in report.entries:
        if isinstance(entry, Group):
            out.append(f"  {entry.title}")
            out += [f"    {line}" for line in entry.lines]
        else:
            out.append(f"  {entry}")
    return out


# ---------------------------------------------------------------------------
# Descriptions
# ---------------------------------------------------------------------------

def load_types() -> Dict[str, hwdesc.PpType]:
    """Reads the peripheral type descriptions of the tree, without those of other platforms than the STM32."""
    paths = []
    for path in sorted(glob.glob(PERIPHERAL_TYPES, recursive=True)):
        if fnmatch.fnmatch(path, PLATFORM_FILES) and not fnmatch.fnmatch(path, STM32_FILES):
            continue
        with open(path, encoding="utf-8") as f:
            if re.search(r"^nodeflight-peripherals\b", f.read(), re.MULTILINE):
                paths.append(path)
    try:
        return hwdesc.load_types(paths, [os.path.join(REPO, "src")])
    except (hwdesc.HwdescError, moddesc.ModdescError) as e:
        raise CheckError(f"Invalid peripheral type description: {e}") from None


def chip_names(path: str, text: str) -> List[str]:
    """Returns the names of the chip nodes of a family description."""
    try:
        nodes = parse_kdl(path, text)
    except KdlError as e:
        raise CheckError(f"Invalid description {path}: {e.message}") from None
    return [str(n.args[0]) for n in nodes if n.name == "chip" and n.args]


def parse_chips(path: str, types: Mapping[str, hwdesc.PpType], wanted: Union[Set[str], None]) -> List[hwdesc.Chip]:
    """Parses a family description and returns its chips, or those named in wanted."""
    try:
        with open(path, encoding="utf-8") as f:
            text = f.read()
    except OSError as e:
        raise CheckError(f"Cannot read {path}: {e.strerror}") from None
    chips = []
    for name in chip_names(path, text):
        if wanted is not None and name not in wanted:
            continue
        try:
            chips.append(hwdesc.parse_chip(path, text, name, dict(types)))
        except hwdesc.HwdescError as e:
            raise CheckError(f"Invalid description: {e}") from None
    return chips


def part_pattern(chip: str) -> str:
    """Returns the file name pattern of the parts of a chip: stm32f722xe is STM32F722?E.json, x the package."""
    return chip.replace("x", "?").upper() + ".json"


# ---------------------------------------------------------------------------
# Data
# ---------------------------------------------------------------------------

def _git(*args: str) -> str:
    env = dict(os.environ, GIT_TERMINAL_PROMPT="0")
    try:
        result = subprocess.run(["git", *args], capture_output=True, text=True, env=env)
    except OSError as e:
        raise CheckError(f"Cannot run git: {e.strerror}") from None
    if result.returncode != 0:
        detail = (result.stderr.strip().splitlines() or ["no output"])[-1]
        raise CheckError(f"Cannot fetch data, git {args[0] if args[0] != '-C' else args[2]} failed: {detail}")
    return result.stdout


def fetch(cache: str, patterns: Sequence[str]) -> None:
    """Makes or updates a shallow checkout of the data in cache with only the part files of the patterns."""
    if not os.path.isdir(os.path.join(cache, ".git")):
        os.makedirs(os.path.dirname(cache), exist_ok=True)
        # Without blobs and without a checkout, the clone holds only the trees of the last commit; the checkout
        # below fetches the blobs of the part files.
        _git("clone", "--quiet", "--depth=1", "--filter=blob:none", "--no-checkout", f"--branch={DATA_BRANCH}",
             DATA_URL, cache)
    else:
        _git("-C", cache, "fetch", "--quiet", "--depth=1", "origin", DATA_BRANCH)
    # Non-cone patterns select single files; cone mode selects whole directories
    _git("-C", cache, "sparse-checkout", "set", "--no-cone", *[f"/{CHIPS_DIR}/{p}" for p in patterns])
    _git("-C", cache, "reset", "--quiet", "--hard", f"origin/{DATA_BRANCH}")


def data_revision(directory: str) -> str:
    """Returns the commit of a data checkout, or `unknown` for a directory without git."""
    try:
        result = subprocess.run(["git", "-C", directory, "rev-parse", "--short", "HEAD"],
                                capture_output=True, text=True)
    except OSError:
        return "unknown"
    return result.stdout.strip() if result.returncode == 0 else "unknown"


def load_parts(directory: str, chip: str) -> Dict[str, dict]:
    """Reads the part files of a chip from the data."""
    chips_dir = os.path.join(directory, CHIPS_DIR)
    try:
        names = sorted(n for n in os.listdir(chips_dir) if fnmatch.fnmatchcase(n, part_pattern(chip)))
    except OSError as e:
        raise CheckError(f"Cannot read data directory {chips_dir}: {e.strerror}") from None
    if not names:
        raise CheckError(f"Missing parts {part_pattern(chip)} of chip {chip} in {chips_dir}")
    parts = {}
    for name in names:
        try:
            with open(os.path.join(chips_dir, name), encoding="utf-8") as f:
                parts[name[:-len(".json")]] = json.load(f)
        except (OSError, ValueError) as e:
            raise CheckError(f"Cannot read data file {name}: {e}") from None
    return parts


# ---------------------------------------------------------------------------
# Main
# ---------------------------------------------------------------------------

def arguments() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="hwdesc_check.py",
        description="Compares the hardware descriptions of the STM32 families with embassy's stm32-data. "
                    "Exit status 0 without differences, 1 with differences, 2 on errors.",
        epilog="Markers: '-' in the description, not in the data; '+' in the data, not in the description; "
               "'~' information. See docs/hardware_descriptions.md.")
    parser.add_argument("families", nargs="*", metavar="family.nfchip",
                        help="family descriptions (default: src/target/stm32f/*/*.nfchip)")
    parser.add_argument("--data", metavar="dir",
                        help="a checkout of stm32-data-generated (default: a sparse checkout in "
                             "~/.cache/nodeflight/stm32-data-generated, fetched on each run)")
    parser.add_argument("--chip", action="append", metavar="name",
                        help="check only this chip; repeat for more")
    return parser


def run(args: argparse.Namespace) -> int:
    families = args.families or sorted(p for p in glob.glob(DEFAULT_FAMILIES) if _is_hardware(p))
    if not families:
        raise CheckError("Missing family descriptions")
    types = load_types()
    wanted = set(args.chip) if args.chip else None
    chips: List[Tuple[str, hwdesc.Chip]] = []
    for path in families:
        chips += [(path, c) for c in parse_chips(path, types, wanted)]
    if wanted is not None:
        unknown = wanted - {c.name for _, c in chips}
        if unknown:
            raise CheckError(f"Unknown chip {', '.join(sorted(unknown))}, not in the family descriptions")
    validate_type_map(types, {i.ptype for _, c in chips for i in c.hardware.instances})

    directory = args.data
    if directory is None:
        directory = CACHE_DIR
        fetch(directory, sorted({part_pattern(c.name) for _, c in chips}))
    if not os.path.isdir(os.path.join(directory, CHIPS_DIR)):
        raise CheckError(f"Missing data directory {os.path.join(directory, CHIPS_DIR)}")
    print(f"data stm32-data-generated {data_revision(directory)} ({directory})")

    total = 0
    different = 0
    for path, chip in chips:
        data = data_chip(load_parts(directory, chip.name))
        source = os.path.relpath(path, REPO) if os.path.abspath(path).startswith(REPO + os.sep) else path
        report = compare_chip(chip, source, types, data)
        for line in render(report):
            print(line)
        total += report.differences
        different += 1 if report.differences else 0
    print(f"{total} differences in {different} of {len(chips)} chips")
    return EXIT_DIFFERENT if total else EXIT_CLEAN


def _is_hardware(path: str) -> bool:
    with open(path, encoding="utf-8") as f:
        return re.search(r"^nodeflight-hardware\b", f.read(), re.MULTILINE) is not None


def main() -> int:
    args = arguments().parse_args()
    try:
        return run(args)
    except CheckError as e:
        print(e, file=sys.stderr)
        return EXIT_ERROR


if __name__ == "__main__":
    sys.exit(main())
