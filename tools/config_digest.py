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

    config_digest.py [--stream] <deployment directory>

The digest is SHA-256 over the canonical stream of the executed lines, see
docs/identity.md: the words of each line joined by one space and followed by
a newline, in execution order. Loading starts at /int/boot.nfll; an `inc` line
queues a file, which loads after the files queued before it (FIFO), once the
current file ends. Comments and blank lines are left out.

`/int/<path>` is read from `<deployment directory>/<path>`; any other path,
such as one on `/ext`, cannot be resolved and is an error. The words are split
as `strops_split_argv()` in src/lib/strops.c does. Only `inc` lines are
checked: the digest equals that of the device when the device loads the same
files completely (`load: complete`).

Prints the digest in hex, or with `--stream` the canonical stream itself.
Exits with 1 and an error on stderr when a file cannot be read or loaded.
"""

import hashlib
import os
import sys

ROOT = "/int/boot.nfll"
INT_PREFIX = "/int/"

# Limits of src/core/config.c: bytes of a line without its newline, words of a
# line, and files queued at a time (a ring of 16 slots, one kept free)
LINE_MAX = 509
NUM_ARGS = 32
QUEUE_MAX = 15


class DigestError(Exception):
    """A configuration the firmware would not load as this script reads it."""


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


def resolve(deployment, path):
    """Maps a path of the device to a file of the deployment."""
    if not path.startswith(INT_PREFIX):
        raise DigestError(f"Cannot resolve {path}")
    return os.path.join(deployment, path[len(INT_PREFIX):])


def canonical_stream(deployment):
    """Returns the canonical stream of a deployment, as bytes."""
    stream = []
    queue = [ROOT]
    while queue:
        path = queue.pop(0)
        local = resolve(deployment, path)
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
    return "".join(stream).encode("ascii")


def main(argv):
    args = argv[1:]
    show_stream = False
    if args and args[0] == "--stream":
        show_stream = True
        args = args[1:]
    if len(args) != 1:
        print(f"[usage error]: Expected {argv[0]} [--stream] <deployment directory>", file=sys.stderr)
        return 1
    try:
        stream = canonical_stream(args[0])
    except DigestError as err:
        print(f"[digest error]: {err}", file=sys.stderr)
        return 1
    if show_stream:
        sys.stdout.write(stream.decode("ascii"))
    else:
        print(hashlib.sha256(stream).hexdigest())
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
