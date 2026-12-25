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

"""Writes one local file to a NodeFlight device over NFCP FILE.

    python3 -I tools/nfcp_put.py --port <dev> <local file> <remote path>

Creates the missing parent directories (MKDIR), opens the remote file for
writing (created or emptied), writes it in chunks, closes it and compares the
CRC-32 ranges of the stored file with the local file. The link and framing code
is that of nfcp_check.py.

Exits with 1 and `[nfcp error]: ...` on stderr on a failure.
"""

import argparse
import importlib.util
import os
import struct
import sys

# FILE operations and statuses of docs/nfcp-specification.md
OPEN, CLOSE, MKDIR_OP = 2, 5, 8
WRITE = 4
EXISTS = 3


def load_check_module():
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "nfcp_check.py")
    spec = importlib.util.spec_from_file_location("nfcp_check", path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def make_dirs(chk, link, remote):
    """Creates each missing directory below the volume of the remote path; the volume is the first component."""
    parts = remote.strip("/").split("/")[:-1]
    for count in range(2, len(parts) + 1):
        path = "/" + "/".join(parts[:count])
        try:
            link.call(chk.FILE, MKDIR_OP, path.encode(), ok=(0, EXISTS))
        except chk.CheckError as err:
            raise chk.CheckError(f"Cannot create {path}: {err}") from err


def put(chk, link, data, remote):
    link.open_session()
    make_dirs(chk, link, remote)
    try:
        link.call(chk.FILE, OPEN, b"\x01" + remote.encode())
    except chk.CheckError as err:
        raise chk.CheckError(f"Cannot open {remote}: {err}") from err
    step = link.max_packet - 11
    try:
        for offset in range(0, len(data), step):
            chunk = data[offset:offset + step]
            link.call(chk.FILE, WRITE, struct.pack(">II", offset, chk.crc32(chunk)) + chunk)
    except chk.CheckError as err:
        raise chk.CheckError(f"Cannot write {remote}: {err}") from err
    link.call(chk.FILE, CLOSE)
    try:
        chk.file_crc_check(link, remote, data)
    except chk.CheckError as err:
        raise chk.CheckError(f"Cannot verify {remote}: {err}") from err


def main(argv):
    parser = argparse.ArgumentParser(description="Write one file to a NodeFlight device over NFCP")
    parser.add_argument("--port", required=True)
    parser.add_argument("local")
    parser.add_argument("remote")
    args = parser.parse_args(argv[1:])
    chk = load_check_module()
    try:
        if not args.remote.startswith("/") or args.remote.endswith("/"):
            raise chk.CheckError(f"Invalid remote path {args.remote}")
        try:
            with open(args.local, "rb") as file:
                data = file.read()
        except OSError as err:
            raise chk.CheckError(f"Cannot read {args.local}: {err.strerror}") from err
        link = chk.Link(args.port)
        try:
            put(chk, link, data, args.remote)
        finally:
            try:
                link.close()
            except OSError:
                pass
    except (chk.CheckError, OSError) as err:
        print(f"[nfcp error]: {err}", file=sys.stderr)
        return 1
    print(f"{args.remote}: {len(data)} B written")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
