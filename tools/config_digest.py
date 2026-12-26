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

"""Computes the config digest of a deployment, as the firmware does at load.

    config_digest.py [--stream] [--outcome] [--ext <directory>] <deployment directory>

The digest is SHA-256 over the canonical stream of the executed lines, see
docs/identity.md: the words of each line joined by one space and followed by
a newline, in execution order. Loading starts at /int/boot.nfnet; an `inc` line
queues a file, which loads after the files queued before it (FIFO), once the
current file ends. Comments and blank lines are left out.

`/int/<path>` is read from `<deployment directory>/<path>`, and with `--ext`
`/ext/<path>` from `<directory>/<path>`. A file below `/int` that is missing is
an error. A file that does not resolve on `/ext`, because `--ext` is absent or
the file is missing, ends the load as on the device: the `inc` line that
queued it is in the stream, the file is not, and no later file loads (the
state is "stopped at a line", line 0, at the path). The words are split as
`strops_split_argv()` in src/lib/strops.c does. Only `inc` lines are checked:
the digest equals that of the device when the device loads the same files.

Prints the digest in hex, with `--stream` the canonical stream itself, with
`--outcome` the expected load outcome after the digest: `load: complete` or
`load: stopped outside a stage at <path>, line 0`. Exits with 1 and an error
on stderr when a file cannot be read or loaded.
"""

from dataclasses import dataclass

import hashlib
import os
import sys

ROOT = "/int/boot.nfnet"
INT_PREFIX = "/int/"
EXT_PREFIX = "/ext/"

# Limits of src/core/config.c: bytes of a line without its newline, words of a
# line, and files queued at a time (a ring of 16 slots, one kept free)
LINE_MAX = 509
NUM_ARGS = 32
QUEUE_MAX = 15


class DigestError(Exception):
    """A configuration the firmware would not load as this script reads it."""


@dataclass(frozen=True)
class Complete:
    """Every queued file loaded."""


@dataclass(frozen=True)
class StoppedAt:
    """The file at `path` could not be opened: the load stops outside a stage, at line 0."""
    path: str


@dataclass(frozen=True)
class Load:
    """The stream of the executed lines and how the load ends."""
    stream: bytes
    outcome: Complete | StoppedAt


def split_argv(line):
    """Splits a line into words as strops_split_argv() does.

    Words are separated by spaces only. A double quote anywhere in a word
    opens or closes a quoted part and is dropped; inside it spaces and
    newlines belong to the word. An unterminated quote runs to the end of
    the line, the newline included.
    """
    words = []
    pos = 0

    def char(index):
        return line[index] if index < len(line) else "\0"

    while char(pos) not in "\n\0":
        while char(pos) == " ":
            pos += 1
        if char(pos) in "\n\0":
            break
        if len(words) == NUM_ARGS:
            raise DigestError(f"Words >{NUM_ARGS}")
        word = []
        quoted = False
        while char(pos) != "\0":
            if char(pos) == '"':
                quoted = not quoted
            elif not quoted and char(pos) in " \n":
                break
            else:
                word.append(char(pos))
            pos += 1
        words.append("".join(word))
        # The character that ended the word is skipped, unless it is the end
        if char(pos) != "\0":
            pos += 1
    return words


def read_lines(path):
    """Yields the lines of a file as f_gets() gives them, the newline kept."""
    with open(path, "rb") as file:
        data = file.read()
    # f_gets() with FF_STRF_ENCODE 0 converts each byte through ff_oem2uni()
    # and skips a byte that converts to 0, so a NUL is dropped from the line
    # and does not count towards its length. Non-ASCII bytes convert by the
    # code page and are not part of the format.
    data = data.replace(b"\0", b"")
    for byte in data:
        if byte >= 0x80:
            raise DigestError(f"Non-ASCII byte 0x{byte:02x}")
    text = data.decode("ascii")
    start = 0
    while start < len(text):
        end = text.find("\n", start)
        end = len(text) if end < 0 else end + 1
        line = text[start:end]
        if len(line.rstrip("\n")) > LINE_MAX:
            raise DigestError(f"Line >{LINE_MAX}B")
        yield line
        start = end


def resolve(deployment, ext, path):
    """Maps a path of the device to a local file; None for an `/ext` path without a mapping."""
    if path.startswith(INT_PREFIX):
        return os.path.join(deployment, path[len(INT_PREFIX):])
    if path.startswith(EXT_PREFIX):
        return None if ext is None else os.path.join(ext, path[len(EXT_PREFIX):])
    raise DigestError(f"Cannot resolve {path}")


def load(deployment, ext=None):
    """Loads a deployment as the device does and returns a Load.

    A missing `/ext` file ends the load, like a failed f_open() in cf_load_file():
    the `inc` line is already in the stream (identity_config_line() follows
    cf_exec_line()), and cf_init() loads no further file.
    """
    stream = []
    queue = [ROOT]
    while queue:
        path = queue.pop(0)
        local = resolve(deployment, ext, path)
        if local is None or (path.startswith(EXT_PREFIX) and not os.path.isfile(local)):
            return Load("".join(stream).encode("ascii"), StoppedAt(path))
        try:
            lines = list(read_lines(local))
        except OSError as err:
            raise DigestError(f"Cannot open {path}: {err.strerror}") from err
        for number, line in enumerate(lines, 1):
            try:
                words = split_argv(line)
                if not words or words[0].startswith("#"):
                    continue
                if words[0] == "inc":
                    if len(words) != 2:
                        raise DigestError(f"Args {len(words) - 1}, need 1")
                    if len(queue) == QUEUE_MAX:
                        raise DigestError("Inc queue full")
                    queue.append(words[1])
            except DigestError as err:
                raise DigestError(f"{path}:{number}: {err}") from err
            stream.append(" ".join(words) + "\n")
    return Load("".join(stream).encode("ascii"), Complete())


def canonical_stream(deployment, ext=None):
    """Returns the canonical stream of a deployment, as bytes."""
    return load(deployment, ext).stream


def describe(outcome):
    """Returns the text of an expected load outcome."""
    if isinstance(outcome, StoppedAt):
        return f"load: stopped outside a stage at {outcome.path}, line 0"
    return "load: complete"


def main(argv):
    args = argv[1:]
    show_stream = False
    show_outcome = False
    ext = None
    while args and args[0] in ("--stream", "--outcome", "--ext"):
        if args[0] == "--ext":
            if len(args) < 2:
                break
            ext = args[1]
            args = args[2:]
            continue
        show_stream = show_stream or args[0] == "--stream"
        show_outcome = show_outcome or args[0] == "--outcome"
        args = args[1:]
    if len(args) != 1:
        print(f"[usage error]: Expected {argv[0]} [--stream] [--outcome] [--ext <directory>] <deployment directory>",
              file=sys.stderr)
        return 1
    try:
        result = load(args[0], ext)
    except DigestError as err:
        print(f"[digest error]: {err}", file=sys.stderr)
        return 1
    if show_stream:
        sys.stdout.write(result.stream.decode("ascii"))
    else:
        print(hashlib.sha256(result.stream).hexdigest())
    if show_outcome:
        print(describe(result.outcome))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
