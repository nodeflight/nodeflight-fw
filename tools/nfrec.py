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

"""Reads and writes records of samples, the format `.nfrec` of docs/record_format.md.

    nfrec.py info <record>
    nfrec.py to-csv <record> [<csv>]
    nfrec.py from-csv [--type <channel>=<type>]... [--schedule <name>] [--period <seconds>]
                      [--decimation <runs>] <csv> <record>
    nfrec.py step [--from <value>] [--to <value>] --at <seconds> <channel> <record>

`info` prints the head, the channels, and the count, gaps and duration of the
samples.

`to-csv` writes a line per sample, to the standard output without <csv>: its
number, its time since the first sample in microseconds, and the values. A
float has the fewest digits that give the same value back.

`from-csv` takes the columns `number` (optional, from 0 by default), then
`time_us`, an integer, or `time`, in seconds, and a column per channel. The
first sample is at time 0. A channel has the type `float` unless `--type`
gives `bool` or `int`. Without build and configuration, the digests are 0.

`step` writes the stimulus of a step response: a channel of the `--type` float
(the default) or bool that goes from `--from` (0) to `--to` (1) at the time
`--at`.

As a module: Record, read(), write(). Exits with 1 and an error on stderr for
a file that cannot be read, or that is malformed.
"""

from dataclasses import dataclass, field
from decimal import ROUND_FLOOR, Decimal, InvalidOperation

import argparse
import csv
import math
import struct
import sys

MAGIC = b"\x89NFREC\r\n"
VERSION = 1

# magic, version, header size, build ID length, build ID, config digest, parameter digest, period, decimation,
# channel count, length of the schedule name
HEAD = struct.Struct(">8sHHB20s32s32sfIBB")
CHANNEL = struct.Struct(">BB")

NAME_MAX = 64
CHANNELS_MAX = 255

# Value types (core/link.h): code, format of a value
TYPES = {"float": (1, "f"), "bool": (2, "I"), "int": (3, "i")}
TYPE_NAMES = {code: name for name, (code, _) in TYPES.items()}


class RecordError(Exception):
    """A record or table that is malformed. The arguments are the error code and the text."""

    def __str__(self):
        return f"[{self.args[0]}]: {self.args[1]}"


def format_error(text):
    return RecordError("format error", text)


@dataclass
class Channel:
    name: str
    type: str = "float"


@dataclass
class Sample:
    number: int
    # Since the previous sample of the file, in microseconds
    time_us: int
    values: tuple


@dataclass
class Record:
    channels: list
    samples: list = field(default_factory=list)
    schedule: str = ""
    # Nominal, in seconds, before decimation; 0 if unknown
    period: float = 0.0
    decimation: int = 1
    build_id: bytes = b""
    config_digest: bytes = bytes(32)
    param_digest: bytes = bytes(32)


def sample_struct(channels):
    """Returns the layout of a sample: number, time and values."""
    return struct.Struct(">II" + "".join(TYPES[channel.type][1] for channel in channels))


def encode_name(name, shortest):
    data = name.encode()
    if not shortest <= len(data) <= NAME_MAX or b"\0" in data:
        raise format_error(f"Invalid name {name!r}")
    return data


def encode(record):
    """Returns the bytes of a record."""
    names = [channel.name for channel in record.channels]
    if not 1 <= len(names) <= CHANNELS_MAX:
        raise format_error(f"Invalid channel count {len(names)}")
    if len(set(names)) != len(names):
        raise format_error("Duplicate channel name")
    schedule = encode_name(record.schedule, 0)
    channels = b""
    for channel in record.channels:
        name = encode_name(channel.name, 1)
        channels += CHANNEL.pack(TYPES[channel.type][0], len(name)) + name
    try:
        head = HEAD.pack(
            MAGIC, VERSION, HEAD.size + len(schedule) + len(channels), len(record.build_id), record.build_id,
            record.config_digest, record.param_digest, record.period, record.decimation, len(names), len(schedule))
        layout = sample_struct(record.channels)
        samples = [layout.pack(sample.number, sample.time_us, *sample.values) for sample in record.samples]
    except (struct.error, OverflowError) as err:
        raise format_error(f"Value out of range: {err}") from err
    data = b"".join([head, schedule, channels, *samples])
    # The rules of a reader hold for a writer too
    decode(data)
    return data


def decode_name(data, shortest):
    if not shortest <= len(data) <= NAME_MAX or b"\0" in data:
        raise format_error("Invalid name")
    try:
        return data.decode()
    except UnicodeDecodeError as err:
        raise format_error("Invalid name, expected UTF-8") from err


def decode(data):
    """Reads a record from bytes; drops a sample that the end of the data cuts."""
    if data[:len(MAGIC)] != MAGIC[:len(data)]:
        raise format_error("Invalid magic")
    if len(data) >= 10 and struct.unpack_from(">H", data, 8)[0] != VERSION:
        raise format_error("Unsupported version")
    if len(data) < HEAD.size:
        raise format_error("Truncated header")
    (_, _, size, build_id_len, build_id, config_digest, param_digest, period, decimation, count,
     schedule_len) = HEAD.unpack_from(data)
    if (build_id_len > len(build_id) or not math.isfinite(period) or period < 0 or decimation == 0 or count == 0 or
            schedule_len > NAME_MAX or size < HEAD.size + schedule_len):
        raise format_error("Invalid header")
    if len(data) < size:
        raise format_error("Truncated header")

    head = data[:size]
    pos = HEAD.size + schedule_len
    schedule = decode_name(head[HEAD.size:pos], 0)
    channels = []
    for _ in range(count):
        if pos + CHANNEL.size > size:
            raise format_error("Invalid header")
        code, length = CHANNEL.unpack_from(head, pos)
        pos += CHANNEL.size
        if code not in TYPE_NAMES or pos + length > size:
            raise format_error("Invalid channel")
        channels.append(Channel(decode_name(head[pos:pos + length], 1), TYPE_NAMES[code]))
        pos += length
    if len({channel.name for channel in channels}) != count:
        raise format_error("Duplicate channel name")

    layout = sample_struct(channels)
    bools = [index for index, channel in enumerate(channels) if channel.type == "bool"]
    samples = []
    end = size + (len(data) - size) // layout.size * layout.size
    for number, time_us, *values in layout.iter_unpack(data[size:end]):
        if not samples:
            if time_us != 0:
                raise format_error("Invalid time of first sample")
        elif not 1 <= (number - samples[-1].number) % 2**32 < 2**31:
            raise format_error(f"Invalid sample number {number}")
        if any(values[index] > 1 for index in bools):
            raise format_error(f"Invalid bool in sample {number}")
        samples.append(Sample(number, time_us, tuple(values)))
    return Record(channels, samples, schedule, period, decimation, build_id[:build_id_len], config_digest, param_digest)


def read(path):
    """Reads a record from a file."""
    with open(path, "rb") as file:
        return decode(file.read())


def write(path, record):
    """Writes a record to a file."""
    data = encode(record)
    with open(path, "wb") as file:
        file.write(data)


def float_text(value):
    """Returns the shortest decimal text that gives the same binary32 as value."""
    for digits in range(1, 9):
        text = f"{value:.{digits}g}"
        try:
            if struct.pack(">f", float(text)) == struct.pack(">f", value):
                return text
        except OverflowError:
            # Rounded up beyond the largest binary32
            pass
    # 9 digits give every binary32 back
    return f"{value:.9g}"


def value_text(value, type_name):
    if type_name == "float":
        return float_text(value)
    return str(value)


def write_csv(record, file):
    """Writes the samples as a table; the times count from the first sample."""
    out = csv.writer(file, lineterminator="\n")
    out.writerow(["number", "time_us"] + [channel.name for channel in record.channels])
    time_us = 0
    for sample in record.samples:
        time_us += sample.time_us
        values = [value_text(value, channel.type) for value, channel in zip(sample.values, record.channels)]
        out.writerow([sample.number, time_us] + values)


def parse_time(text, column):
    """Returns a time in microseconds, rounded down."""
    try:
        if column == "time_us":
            return int(text)
        return int((Decimal(text.strip()) * 1000000).to_integral_value(ROUND_FLOOR))
    except (ValueError, OverflowError, InvalidOperation) as err:
        raise format_error(f"Invalid time {text!r}") from err


def parse_value(text, type_name):
    try:
        value = float(text) if type_name == "float" else int(text)
    except ValueError as err:
        raise format_error(f"Invalid {type_name} {text!r}") from err
    if type_name == "bool" and value not in (0, 1):
        raise format_error(f"Invalid bool {text!r}, expected 0 or 1")
    return value


def read_csv(file, types):
    """Reads the channels and samples of a table; types has the types of channels other than float."""
    rows = csv.reader(file)
    header = next(rows, [])
    numbered = header[:1] == ["number"]
    first = 1 if numbered else 0
    if len(header) < first + 2 or header[first] not in ("time_us", "time"):
        raise format_error("Invalid table header, expected number (optional), time_us or time, and channels")
    names = header[first + 1:]
    for name, type_name in types.items():
        if name not in names:
            raise RecordError("argument error", f"Unknown channel {name}")
        if type_name not in TYPES:
            raise RecordError("argument error", f"Unknown type {type_name}, expected float, bool or int")
    record = Record([Channel(name, types.get(name, "float")) for name in names])
    last_us = 0
    for row in rows:
        if not row:
            continue
        try:
            if len(row) != len(header):
                raise format_error(f"Values {len(row)}, need {len(header)}")
            time_us = parse_time(row[first], header[first])
            if not record.samples and time_us != 0:
                raise format_error("Invalid time of first sample, expected 0")
            if time_us < last_us:
                raise format_error("Time before that of the previous sample")
            number = parse_value(row[0], "int") if numbered else len(record.samples)
            values = tuple(parse_value(text, channel.type) for text, channel in zip(row[first + 1:], record.channels))
        except RecordError as err:
            raise RecordError(err.args[0], f"{err.args[1]}, line {rows.line_num}") from err
        record.samples.append(Sample(number, time_us - last_us, values))
        last_us = time_us
    return record


def step_record(channel, at, before, after):
    """Returns a record of a channel that goes from before to after at a time in seconds, given as text."""
    at_us = parse_time(at, "time")
    if at_us < 0:
        raise format_error(f"Invalid time {at}, expected 0 or later")
    samples = [Sample(0, 0, (before,)), Sample(1, at_us, (after,))]
    # The first sample of a record is at time 0, so a step at 0 is one sample
    return Record([channel], samples if at_us else [Sample(0, 0, (after,))])


def info_lines(record):
    """Yields the lines of `info`."""
    yield f"schedule:   {record.schedule or '-'}"
    yield f"period:     {float_text(record.period)} s"
    yield f"decimation: {record.decimation}"
    yield f"build:      {record.build_id.hex() or '-'}"
    yield f"config:     {record.config_digest.hex()}"
    yield f"parameters: {record.param_digest.hex()}"
    for index, channel in enumerate(record.channels):
        yield f"channel {index}:  {channel.name} {channel.type}"
    steps = [(new.number - old.number) % 2**32 for old, new in zip(record.samples, record.samples[1:])]
    duration = sum(sample.time_us for sample in record.samples)
    missing = sum(step - 1 for step in steps)
    yield (f"samples:    {len(record.samples)} over {duration} us, {missing} missing in "
           f"{sum(step > 1 for step in steps)} gaps")


def type_option(text):
    name, separator, type_name = text.rpartition("=")
    if not separator:
        raise argparse.ArgumentTypeError("expected <channel>=<type>")
    return name, type_name


def parse_args(argv):
    parser = argparse.ArgumentParser(description="Reads and writes .nfrec records, see docs/record_format.md.")
    commands = parser.add_subparsers(dest="command", required=True)
    info = commands.add_parser("info", help="print head and extent of a record")
    info.add_argument("record")
    to_csv = commands.add_parser("to-csv", help="convert a record to a table")
    to_csv.add_argument("record")
    to_csv.add_argument("csv", nargs="?")
    from_csv = commands.add_parser("from-csv", help="convert a table to a record")
    from_csv.add_argument("--type", type=type_option, action="append", default=[], metavar="CHANNEL=TYPE")
    from_csv.add_argument("--schedule", default="")
    from_csv.add_argument("--period", type=float, default=0.0)
    from_csv.add_argument("--decimation", type=int, default=1)
    from_csv.add_argument("csv")
    from_csv.add_argument("record")
    step = commands.add_parser("step", help="write a step stimulus")
    step.add_argument("--type", choices=("float", "bool"), default="float")
    step.add_argument("--from", default="0", dest="before", metavar="VALUE")
    step.add_argument("--to", default="1", dest="after", metavar="VALUE")
    step.add_argument("--at", required=True, metavar="SECONDS")
    step.add_argument("channel")
    step.add_argument("record")
    return parser.parse_args(argv)


def run(args):
    if args.command == "info":
        for line in info_lines(read(args.record)):
            print(line)
    elif args.command == "to-csv":
        record = read(args.record)
        if args.csv is None:
            write_csv(record, sys.stdout)
        else:
            with open(args.csv, "w", newline="", encoding="utf-8") as file:
                write_csv(record, file)
    elif args.command == "step":
        write(args.record, step_record(
            Channel(args.channel, args.type), args.at,
            parse_value(args.before, args.type), parse_value(args.after, args.type)))
    else:
        with open(args.csv, newline="", encoding="utf-8") as file:
            record = read_csv(file, dict(args.type))
        record.schedule = args.schedule
        record.period = args.period
        record.decimation = args.decimation
        write(args.record, record)


def main(argv):
    try:
        run(parse_args(argv))
    except RecordError as err:
        print(err, file=sys.stderr)
        return 1
    except UnicodeDecodeError:
        print("[format error]: Invalid table, expected UTF-8", file=sys.stderr)
        return 1
    except OSError as err:
        print(f"[io error]: Cannot access {err.filename}: {err.strerror}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
