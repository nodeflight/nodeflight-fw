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

"""Smoke test of a NodeFlight device over NFCP, run from the host.

    python3 -I tools/nfcp_check.py --port <dev> --deployment <dir> [--ext <dir>] [--ext-write] [--reset]
    python3 -I tools/nfcp_check.py --selftest

`--port` is the USB CDC port of the device, such as
`/dev/serial/by-id/usb-NodeFlight_nodeflight-stm32f722xe_*-if00`.
`--deployment` is `deployments/<name>`: its sources and the image
`out/<name>/l1conf.img` (read with mtools) are the reference for `/int`, and its
`var` lines for the parameter digest.

Checks: session and identity, STATE, CAP, LIST of `/` and `/int`, CRC-32 of each
`/int` file, PARAM (LIST, GET, GET_DIGEST, a SET of `test_kp` and back).
`--ext-write` writes a 20 KB file below `/ext/nfcheck/` and removes it again.
`--reset` ends with MGMT RESET and waits for the port.

`--ext <dir>` maps `/ext/<path>` to `<dir>/<path>` for the files that the
configuration loads from `/ext` (see config_digest.py), and compares each file
below `<dir>` with the card by CRC-32. Without a file that resolves, the
expected load is a stop outside a stage at that path, line 0: load state 2 in
the identity block and in STATE GET_LOAD, with that path. A load that stops so
is the expected state of a card without its `/ext/nf/main.nfnet`. NFCP does not
report the count of started stages; the boot stage that starts the NFCP module
and defines the parameters is the evidence that stages started.

Prints one line per check and exits with 1 when a check fails. Standard library
only; the port is driven with termios, as pyserial is not required.
"""

import argparse
import fractions
import hashlib
import importlib.util
import os
import random
import select
import struct
import subprocess
import sys
import termios
import time
import zlib

FLAG, ESC = 0x7E, 0x7D
STUFFED = (0x7E, 0x7D, 0x17, 0x19)
MGMT, CAP, FILE, STATE, PARAM = 0, 1, 2, 4, 5
INVALID_CLASS, INVALID_OPERATION = 2, 3
TIMEOUT, TRIES = 1.0, 3
REFRESH = 1.0
CHECKSUM_RANGE = 65536
LOAD_COMPLETE = 1
LOAD_STOPPED_AT_LINE = 2
STATUS = ["OK", "INVALID", "NOT_FOUND", "EXISTS", "READ_ONLY", "DENIED", "BUSY", "NOT_OPEN", "RANGE", "TYPE",
          "CHECKSUM", "IO", "FULL", "NO_SESSION", "BLOCKED"]
VTYPE = {"float": 1, "bool": 2, "int": 3}
EXT_DIR = "/ext/nfcheck"
EXT_SIZE = 20000


class CheckError(Exception):
    pass


def crc16(data):
    crc = 0
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) if crc & 0x8000 else (crc << 1)
            crc &= 0xFFFF
    return crc


def frame(pkt):
    crc = crc16(pkt)
    out = bytearray()
    for b in pkt + bytes([crc >> 8, crc & 0xFF]):
        out += bytes([ESC, b ^ 0x20]) if b in STUFFED else bytes([b])
    return bytes(out) + bytes([FLAG])


def unframe(body):
    """Returns the packet of a frame without its boundary, or None when it is dropped (section 4.4)."""
    if body.endswith(bytes([ESC])) or FLAG in body:
        return None
    out = bytearray()
    esc = False
    for b in body:
        if esc:
            out.append(b ^ 0x20)
            esc = False
        elif b == ESC:
            esc = True
        else:
            out.append(b)
    if esc or len(out) < 2 or crc16(bytes(out[:-2])) != (out[-2] << 8 | out[-1]):
        return None
    return bytes(out[:-2])


def request_header(cls, op, seq):
    return bytes([cls << 2 | 2, op, seq])


def crc32(data):
    return zlib.crc32(data) & 0xFFFFFFFF


def float32_bits(text):
    """Rounds a decimal word to the nearest binary32, ties to even, as strops_parse_float() does.

    struct.pack(">f", float(text)) rounds twice, to binary64 and then to binary32, and differs by one unit for some
    words close to a midpoint. Raises OverflowError for a word that rounds beyond FLT_MAX, which the firmware rejects.
    """
    x = fractions.Fraction(text)
    sign = 0x80000000 if text.lstrip().startswith("-") else 0
    x = abs(x)
    if x == 0:
        return sign
    # 2^e <= x < 2^(e+1), not below the exponent of the subnormals
    e = x.numerator.bit_length() - x.denominator.bit_length()
    if fractions.Fraction(2) ** e > x:
        e -= 1
    e = max(e, -126)
    mant = round(x / fractions.Fraction(2) ** (e - 23))
    if mant == 1 << 24:
        e, mant = e + 1, 1 << 23
    if e > 127:
        raise OverflowError(f"[value error]: Float out of range: {text}")
    if mant < 1 << 23:
        return sign | mant
    return sign | ((e + 127) << 23) | (mant - (1 << 23))


def value_bytes(typ, text):
    if typ == "float":
        return struct.pack(">I", float32_bits(text))
    if typ == "bool":
        return struct.pack(">I", {"true": 1, "false": 0}[text])
    return struct.pack(">i", int(text, 0))


class Port:
    """A raw termios port; the baud rate has no effect on USB CDC."""

    def __init__(self, path):
        self.path = path
        self.fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        attr = termios.tcgetattr(self.fd)
        attr[0] = 0
        attr[1] = 0
        attr[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
        attr[3] = 0
        attr[4] = attr[5] = termios.B115200
        attr[6][termios.VMIN] = 0
        attr[6][termios.VTIME] = 0
        termios.tcsetattr(self.fd, termios.TCSANOW, attr)

    def close(self):
        os.close(self.fd)

    def write(self, data):
        while data:
            select.select([], [self.fd], [], 1.0)
            data = data[os.write(self.fd, data):]

    def read(self, timeout):
        if not select.select([self.fd], [], [], timeout)[0]:
            return b""
        return os.read(self.fd, 4096)


class Link:
    """Sessions and requests of section 5 over a Port."""

    def __init__(self, path):
        self.path = path
        self.port = Port(path)
        self.buf = bytearray()
        self.seq = random.randrange(256)
        self.session = 0
        self.last = 0.0
        self.max_packet = 128
        self.info = None

    def close(self):
        self.port.write(frame(request_header(MGMT, 0, self.next_seq()) + struct.pack(">I", 0)))
        self.port.close()

    def next_seq(self):
        self.seq = (self.seq + 1) & 0xFF
        return self.seq

    def packets(self, timeout):
        """Yields the packets that arrive within `timeout` seconds."""
        end = time.monotonic() + timeout
        while True:
            left = end - time.monotonic()
            if left <= 0:
                return
            self.buf += self.port.read(left)
            while FLAG in self.buf:
                at = self.buf.index(FLAG)
                body = bytes(self.buf[:at])
                del self.buf[:at + 1]
                pkt = unframe(body)
                if pkt:
                    yield pkt

    def transact(self, cls, op, payload, retries=TRIES):
        """Sends a request and returns the payload of its response; the same bytes on each retry."""
        seq = self.next_seq()
        req = request_header(cls, op, seq) + payload
        for _ in range(retries):
            self.port.write(frame(req))
            for pkt in self.packets(TIMEOUT):
                if len(pkt) >= 3 and pkt[0] == (cls << 2 | 3) and pkt[1] == op and pkt[2] == seq:
                    self.last = time.monotonic()
                    return pkt[3:]
                if len(pkt) >= 5 and pkt[0] == 0 and pkt[1] in (INVALID_CLASS, INVALID_OPERATION) \
                        and pkt[2:5] == req[:3]:
                    raise CheckError(f"Rejected: {'class' if pkt[1] == INVALID_CLASS else 'operation'} {cls}/{op}")
        raise CheckError(f"No reply to {cls}/{op}")

    def open_session(self):
        """Opens a session and returns the session information payload."""
        self.session = random.randrange(1, 1 << 32)
        self.port.write(bytes([ESC, FLAG]))
        self.buf.clear()
        info = self.transact(MGMT, 0, struct.pack(">I", self.session))
        if len(info) < 110 or info[0] != 1:
            raise CheckError(f"Invalid session information, {len(info)} B")
        self.max_packet = struct.unpack(">H", info[1:3])[0]
        self.info = info
        return info

    def request(self, cls, op, payload=b"", retries=TRIES):
        """A request of a session; refreshes the session when it is idle for 1 s."""
        if time.monotonic() - self.last > REFRESH:
            if self.transact(MGMT, 0, struct.pack(">I", self.session)):
                raise CheckError("Session restarted")
        return self.transact(cls, op, payload, retries)

    def call(self, cls, op, payload=b"", ok=(0,)):
        """A request whose response starts with a status; returns the payload after it."""
        rsp = self.request(cls, op, payload)
        if not rsp:
            raise CheckError("Empty response")
        if rsp[0] not in ok:
            name = STATUS[rsp[0]] if rsp[0] < len(STATUS) else str(rsp[0])
            raise CheckError(f"Status {name} at {cls}/{op}")
        return rsp[0], rsp[1:]


def parse_identity(block):
    return {
        "load_state": block[0], "flags": block[1], "build_id": bytes(block[3:3 + block[2]]),
        "commit": bytes(block[23:43]), "config": bytes(block[43:75]), "param": bytes(block[75:107]),
    }


def wait_port(path, gone, timeout):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        try:
            present = os.path.exists(path) and os.access(path, os.R_OK | os.W_OK)
        except OSError:
            present = False
        if present != gone:
            return True
        time.sleep(0.1)
    return False


def load_digest_module():
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "config_digest.py")
    spec = importlib.util.spec_from_file_location("config_digest", path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def expected_state(outcome, digest):
    """Returns the load state that the device reports for an expected outcome."""
    return LOAD_STOPPED_AT_LINE if isinstance(outcome, digest.StoppedAt) else LOAD_COMPLETE


def expected_params(stream):
    """Parses the `var` lines of a canonical stream into [(name, type, value bytes, min, max)]."""
    params = []
    for line in stream.decode().splitlines():
        words = line.split(" ")
        if words[0] != "var":
            continue
        name, typ, val = words[1], words[2], words[3]
        if typ == "bool":
            lo, hi = struct.pack(">I", 0), struct.pack(">I", 1)
        elif typ == "int":
            lo, hi = struct.pack(">i", -2**31), struct.pack(">i", 2**31 - 1)
        else:
            # The firmware widens a float range without limits to the infinities (src/core/param.c)
            lo, hi = struct.pack(">f", float("-inf")), struct.pack(">f", float("inf"))
        if len(words) >= 6:
            lo, hi = value_bytes(typ, words[4]), value_bytes(typ, words[5])
        params.append((name, VTYPE[typ], value_bytes(typ, val), lo, hi))
    return params


def param_digest(params):
    h = hashlib.sha256()
    for name, typ, val, _, _ in sorted(params, key=lambda p: p[0].encode()):
        h.update(name.encode() + b"\0" + bytes([typ]) + val)
    return h.digest()


def image_file(image, path):
    res = subprocess.run(["mcopy", "-i", image, "::" + path, "-"], capture_output=True)
    if res.returncode:
        raise CheckError(f"Image {path}: {res.stderr.decode().strip()}")
    return res.stdout


def list_dir(link, path):
    """Returns [(name, type, size)] of a directory."""
    entries = []
    while True:
        _, rsp = link.call(FILE, 1, struct.pack(">H", len(entries)) + path.encode())
        typ, _, size = struct.unpack(">BBI", rsp[:6])
        if typ == 0:
            return entries
        entries.append((rsp[6:].decode(), typ, size))


def file_crc_check(link, path, data):
    """Compares the CHECKSUM ranges of a device file with `data`."""
    offset = 0
    while True:
        _, rsp = link.call(FILE, 9, struct.pack(">II", offset, CHECKSUM_RANGE) + path.encode())
        covered, crc = struct.unpack(">II", rsp[:8])
        part = data[offset:offset + CHECKSUM_RANGE]
        if covered != len(part):
            raise CheckError(f"{path}: covered {covered} B at {offset}, expected {len(part)}")
        if crc != crc32(part):
            raise CheckError(f"{path}: CRC-32 differs at {offset}")
        offset += covered
        if covered == 0 or offset >= len(data):
            return


def read_file(link, path, size):
    link.call(FILE, 2, b"\x00" + path.encode())
    data = bytearray()
    while len(data) < size:
        _, rsp = link.call(FILE, 3, struct.pack(">IH", len(data), link.max_packet - 8))
        chunk = rsp[4:]
        if struct.unpack(">I", rsp[:4])[0] != crc32(chunk):
            raise CheckError(f"{path}: chunk CRC-32 differs at {len(data)}")
        if not chunk:
            raise CheckError(f"{path}: short read, {len(data)} of {size} B")
        data += chunk
    link.call(FILE, 5)
    return bytes(data)


def walk_int(link, path):
    """Yields (path, size) of each file below a directory."""
    for name, typ, size in list_dir(link, path):
        child = f"{path.rstrip('/')}/{name}"
        if typ == 2:
            yield from walk_int(link, child)
        else:
            yield child, size


class Checker:
    def __init__(self, args):
        self.args = args
        self.failed = 0
        self.link = None
        self.params = None

    def run(self, name, func):
        try:
            detail = func()
            print(f"ok: {name}" + (f": {detail}" if detail else ""))
        except Exception as err:  # a failed check must not stop the others
            self.failed += 1
            print(f"FAIL: {name}: {err}")

    def check_session(self):
        info = self.link.open_session()
        ident = parse_identity(info[3:110])
        self.ident = ident
        if ident["load_state"] != self.state:
            raise CheckError(f"Load state {ident['load_state']}, expected {self.state}")
        if not ident["flags"] & 4:
            raise CheckError("Digest flag bit 2 clear")
        dirty = "dirty" if ident["flags"] & 2 else "clean"
        commit = ident["commit"].hex()[:7] if ident["flags"] & 1 else "none"
        return f"version {info[0]}, max packet {self.link.max_packet}, commit {commit} {dirty}, {self.outcome_text}"

    def check_config_digest(self):
        if self.ident["config"] != hashlib.sha256(self.stream).digest():
            raise CheckError(f"Device {self.ident['config'].hex()[:16]}, deployment "
                             f"{hashlib.sha256(self.stream).hexdigest()[:16]}")
        return self.ident["config"].hex()[:16]

    def check_load(self):
        _, rsp = self.link.call(STATE, 1)
        line = struct.unpack(">I", rsp[1:5])[0]
        if rsp[0] != self.state:
            raise CheckError(f"State {rsp[0]}, expected {self.state}, line {line}, {rsp[5:]!r}")
        if self.state == LOAD_COMPLETE:
            return None
        path, _, reason = rsp[5:].partition(b"\0")
        want = self.outcome.path
        if line != 0 or path.decode(errors="replace") != want:
            raise CheckError(f"Stopped at {path.decode(errors='replace')} line {line}, expected {want} line 0")
        return f"stopped at {want}, line 0, {reason.decode(errors='replace')}"

    def check_health(self):
        _, rsp = self.link.call(STATE, 2)
        up, size, used = struct.unpack(">III", rsp[:12])
        if not 0 < used < size:
            raise CheckError(f"Heap {used}/{size}")
        return f"uptime {up} ms, heap {used}/{size}"

    def check_cap(self):
        rsp = self.link.request(CAP, 0)
        rs, pp, md, mhz = struct.unpack(">HHHH", rsp[:8])
        if not (rs and pp and md and mhz):
            raise CheckError(f"Counts {rs} {pp} {md} {mhz}")
        return f"{rs} resources, {pp} peripherals, {md} modules, {mhz} MHz, {rsp[8:].decode()}"

    def check_list(self):
        root = [e[0] for e in list_dir(self.link, "/")]
        if "int" not in root:
            raise CheckError(f"No int in {root}")
        files = [f"{n}{'/' if t == 2 else ''}" for n, t, _ in list_dir(self.link, "/int")]
        return f"/ {root}, /int {files}"

    def check_int_files(self):
        image = os.path.join("out", self.name, "l1conf.img")
        image = os.path.join(self.root, image)
        count = 0
        for path, size in walk_int(self.link, "/int"):
            ref = image_file(image, path[len("/int"):])
            if len(ref) != size:
                raise CheckError(f"{path}: size {size}, image {len(ref)}")
            source = os.path.join(self.args.deployment, path[len("/int/"):])
            if os.path.isfile(source):
                with open(source, "rb") as file:
                    if file.read() != ref:
                        raise CheckError(f"{path}: image differs from {source}")
            if read_file(self.link, path, size) != ref:
                raise CheckError(f"{path}: READ differs from image")
            file_crc_check(self.link, path, ref)
            count += 1
        if not count:
            raise CheckError("No files")
        return f"{count} files"

    def check_ext_files(self):
        """Compares each file below the --ext directory with the card."""
        count = 0
        for base, _, names in sorted(os.walk(self.args.ext)):
            for name in sorted(names):
                local = os.path.join(base, name)
                path = "/ext/" + os.path.relpath(local, self.args.ext).replace(os.sep, "/")
                with open(local, "rb") as file:
                    data = file.read()
                try:
                    file_crc_check(self.link, path, data)
                except CheckError as err:
                    raise CheckError(f"{path} differs from {local}: {err}") from err
                count += 1
        if not count:
            raise CheckError(f"No files in {self.args.ext}")
        return f"{count} files"

    def check_params(self):
        want = self.params
        _, rsp = self.link.call(PARAM, 0)
        count, changes = struct.unpack(">HI", rsp[:6])
        self.changes = changes
        if count != len(want):
            raise CheckError(f"Count {count}, deployment {len(want)}")
        for index in range(count):
            _, rsp = self.link.call(PARAM, 1, struct.pack(">H", index))
            typ, val, lo, hi, name = rsp[0], rsp[1:5], rsp[5:9], rsp[9:13], rsp[13:].decode()
            ref = [p for p in want if p[0] == name]
            if not ref or ref[0][1:] != (typ, val, lo, hi):
                raise CheckError(f"LIST {index} {name}: {typ} {val.hex()} {lo.hex()} {hi.hex()} differs")
            _, got = self.link.call(PARAM, 2, name.encode())
            if got[0] != typ or got[1:5] != val:
                raise CheckError(f"GET {name} differs from LIST")
        return f"{count} parameters"

    def check_param_digest(self):
        _, rsp = self.link.call(PARAM, 0)
        digest = rsp[6:38]
        if digest != param_digest(self.params):
            raise CheckError(f"Device {digest.hex()[:16]}, deployment {param_digest(self.params).hex()[:16]}")
        if digest != self.ident["param"]:
            raise CheckError("Differs from the identity block")
        return digest.hex()[:16]

    def check_param_set(self):
        link = self.link
        _, rsp = link.call(PARAM, 0)
        before = struct.unpack(">I", rsp[2:6])[0]
        _, rsp = link.call(PARAM, 2, b"test_kp")
        orig = rsp[1:5]
        try:
            _, rsp = link.call(PARAM, 3, bytes([1]) + struct.pack(">f", 1.0) + b"test_kp")
        except CheckError as err:
            raise CheckError(f"SET: {err}") from err
        if rsp[1:5] != struct.pack(">f", 1.0):
            raise CheckError("SET did not return the new value")
        _, rsp = link.call(PARAM, 0)
        if struct.unpack(">I", rsp[2:6])[0] != before + 1:
            raise CheckError(f"Change count {struct.unpack('>I', rsp[2:6])[0]}, expected {before + 1}")
        if rsp[6:38] == param_digest(self.params):
            raise CheckError("Digest unchanged by SET")
        link.call(PARAM, 3, bytes([1]) + orig + b"test_kp")
        _, rsp = link.call(PARAM, 0)
        if rsp[6:38] != param_digest(self.params):
            raise CheckError("Digest differs after restore")
        return f"changes {before} -> {struct.unpack('>I', rsp[2:6])[0]}"

    def check_ext_write(self):
        link = self.link
        data = random.randbytes(EXT_SIZE)
        tmp, final = f"{EXT_DIR}/data.tmp", f"{EXT_DIR}/data.bin"
        link.call(FILE, 8, EXT_DIR.encode(), ok=(0, 3))
        link.call(FILE, 2, b"\x01" + tmp.encode())
        step = link.max_packet - 11
        for offset in range(0, len(data), step):
            chunk = data[offset:offset + step]
            link.call(FILE, 4, struct.pack(">II", offset, crc32(chunk)) + chunk)
        back = bytearray()
        while len(back) < len(data):
            _, rsp = link.call(FILE, 3, struct.pack(">IH", len(back), link.max_packet - 8))
            if struct.unpack(">I", rsp[:4])[0] != crc32(rsp[4:]) or not rsp[4:]:
                raise CheckError(f"READ back at {len(back)}")
            back += rsp[4:]
        if bytes(back) != data:
            raise CheckError("READ back differs")
        link.call(FILE, 5)
        file_crc_check(link, tmp, data)
        link.call(FILE, 6, b"\x01" + tmp.encode() + b"\0" + final.encode())
        file_crc_check(link, final, data)
        link.open_session()
        file_crc_check(link, final, data)
        link.call(FILE, 7, final.encode())
        link.call(FILE, 7, EXT_DIR.encode())
        return f"{EXT_SIZE} B written, read back, checksummed, removed"

    def check_reset(self):
        link = self.link
        rsp = link.request(MGMT, 4)
        if rsp[:1] != b"\x00":
            raise CheckError(f"Result {rsp[0] if rsp else 'none'}")
        link.port.close()
        if not wait_port(link.path, True, 5):
            raise CheckError("Port stayed after reset")
        if not wait_port(link.path, False, 20):
            raise CheckError("Port did not return")
        time.sleep(0.5)
        self.link = Link(link.path)
        info = self.link.open_session()
        ident = parse_identity(info[3:110])
        # The load takes a moment; the session information is from the first reply of the new session
        for _ in range(50):
            if ident["load_state"] != 0:
                break
            time.sleep(0.1)
            ident = parse_identity(self.link.open_session()[3:110])
        if ident["load_state"] != self.state:
            raise CheckError(f"Load state {ident['load_state']} after reset, expected {self.state}")
        _, rsp = self.link.call(STATE, 2)
        up = struct.unpack(">I", rsp[:4])[0]
        if up > 15000:
            raise CheckError(f"Uptime {up} ms after reset")
        return f"{self.outcome_text}, uptime {up} ms"

    def main(self):
        args = self.args
        self.root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
        self.name = os.path.basename(os.path.normpath(args.deployment))
        digest = load_digest_module()
        if args.ext is not None and not os.path.isdir(args.ext):
            raise CheckError(f"Missing directory {args.ext}")
        try:
            loaded = digest.load(args.deployment, args.ext)
        except digest.DigestError as err:
            raise CheckError(f"Digest: {err}") from err
        self.stream = loaded.stream
        self.outcome = loaded.outcome
        self.state = expected_state(self.outcome, digest)
        self.outcome_text = digest.describe(self.outcome)
        self.params = expected_params(self.stream)
        self.link = Link(args.port)
        try:
            self.run("session and identity", self.check_session)
            self.run("config digest", self.check_config_digest)
            self.run("STATE GET_LOAD", self.check_load)
            self.run("STATE GET_HEALTH", self.check_health)
            self.run("CAP GET_INFO", self.check_cap)
            self.run("FILE LIST", self.check_list)
            self.run("/int files", self.check_int_files)
            self.run("PARAM LIST and GET", self.check_params)
            self.run("PARAM GET_DIGEST", self.check_param_digest)
            self.run("PARAM SET test_kp", self.check_param_set)
            if args.ext is not None:
                self.run("/ext files", self.check_ext_files)
            if args.ext_write:
                self.run("/ext write", self.check_ext_write)
            if args.reset:
                self.run("MGMT RESET", self.check_reset)
        finally:
            try:
                self.link.close()
            except OSError:
                pass
        print("FAILED" if self.failed else "PASSED")
        return 1 if self.failed else 0


def selftest():
    """Checks the codecs against the examples of the specification (E1, E2 header, E31, E34)."""
    assert crc16(b"123456789") == 0x31C3
    assert crc32(b"123456789") == 0xCBF43926
    assert frame(bytes.fromhex("047d7e03171908")) == bytes.fromhex("047d5d7d5e037d377d39087d5dfb7e")
    assert frame(bytes.fromhex("02000112" "34abcd")) == bytes.fromhex("02000112" "34abcdec7d5d7e")
    assert unframe(bytes.fromhex("047d5d7d5e037d377d39087d5dfb")) == bytes.fromhex("047d7e03171908")
    assert unframe(bytes.fromhex("0200017d7e")) is None
    assert request_header(MGMT, 0, 1) + struct.pack(">I", 0x1234ABCD) == bytes.fromhex("02000112" "34abcd")
    assert request_header(FILE, 9, 17) == bytes.fromhex("0a0911")
    kp = [("kp", 1, struct.pack(">f", 1.5), b"", b""), ("count", 3, struct.pack(">i", 3), b"", b""),
          ("armed", 2, struct.pack(">I", 0), b"", b"")]
    assert param_digest(kp).hex() == "e5e9f8ebae8be7563acab214e4591eb48e4381c646f8253764198a8274f3585b"
    assert param_digest([]).hex() == hashlib.sha256(b"").hexdigest()
    digest = load_digest_module()
    assert expected_state(digest.Complete(), digest) == LOAD_COMPLETE
    assert expected_state(digest.StoppedAt("/ext/nf/main.nfnet"), digest) == LOAD_STOPPED_AT_LINE
    assert float32_bits("6.2831855") == 0x40C90FDB
    assert float32_bits("-0") == 0x80000000
    assert float32_bits("1.0000000596046447753906250000000000000000000000000000001") == 0x3F800001
    assert float32_bits("1.00000005960464477539062500") == 0x3F800000
    assert float32_bits("0.0000000000000000000000000000000000000000000014012984643248170709237295832899161312802619418765157717570682838897910826858606014866381883621215820312500") == 1
    assert float32_bits("340282346638528859811704183484516925440") == 0x7F7FFFFF
    for word in ("340282356779733661637539395458142568448", "1" + "0" * 39):
        try:
            float32_bits(word)
            assert False, word
        except OverflowError:
            pass
    print("selftest ok")
    return 0


def main(argv):
    parser = argparse.ArgumentParser(description="NFCP smoke test of a NodeFlight device")
    parser.add_argument("--port")
    parser.add_argument("--deployment")
    parser.add_argument("--ext")
    parser.add_argument("--ext-write", action="store_true")
    parser.add_argument("--reset", action="store_true")
    parser.add_argument("--selftest", action="store_true")
    args = parser.parse_args(argv[1:])
    if args.selftest:
        return selftest()
    if not args.port or not args.deployment:
        parser.error("--port and --deployment are required")
    try:
        return Checker(args).main()
    except CheckError as err:
        print(f"[check error]: {err}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
