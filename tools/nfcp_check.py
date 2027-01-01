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

    python3 -I tools/nfcp_check.py --port <dev> [--baud <rate>] --deployment <dir> [--ext <dir>] [--ext-write]
        [--reset]
    python3 -I tools/nfcp_check.py --port <dev> --monitor <schedule>[/<n>] <output>... [--seconds <s>]
    python3 -I tools/nfcp_check.py --selftest

`--port` is the USB CDC port of the device, such as
`/dev/serial/by-id/usb-NodeFlight_nodeflight-stm32f722xe_*-if00`, or the Unix
socket of a process of the native target (NODEFLIGHT_NFCP). `--baud` is the baud
rate of a serial adapter on a UART of the device, such as 230400.
`--deployment` is `deployments/<name>`: its sources and the image
`out/<name>/l1conf.img` (read with mtools) are the reference for `/int`, and its
`var` lines for the parameter digest.

Checks: session and identity, a repeated SESSION_ID, STATE, CAP, LIST of `/` and `/int`, CRC-32 of each
`/int` file, PARAM (LIST, GET, GET_DIGEST, a SET of `test_kp` and back), MONITOR, SIM.
`--ext-write` writes a 20 KB file below `/ext/nfcheck/` and removes it again, and
repeats MKDIR, RENAME and REMOVE requests there.
`--reset` ends with MGMT RESET and waits for the port, which stays with `--baud`.

`--ext <dir>` maps `/ext/<path>` to `<dir>/<path>` for the files that the
configuration loads from `/ext` (see config_digest.py), and compares each file
below `<dir>` with the card by CRC-32. Without a file that resolves, the
expected load is a stop outside a stage at that path, line 0: load state 2 in
the identity block and in STATE GET_LOAD, with that path. A load that stops so
is the expected state of a card without its `/ext/nf/main.nfnet`. NFCP does not
report the count of started stages; the boot stage that starts the NFCP module
and defines the parameters is the evidence that stages started.

The check of MONITOR compares LIST with the `monitor` lines of the deployment and
is skipped without one. It takes each error status that one link can cause, then
streams parameters, whose values it knows, on the fastest schedule that runs. With
no schedule running, as on a card without its `/ext/nf/main.nfnet`, only the
statuses are checked.

The check of SIM needs `mod` lines of `sch_sim` in the deployment and is skipped
without one. It takes the error statuses, runs the simulation for 1 s and, with a
free monitor, compares the samples of the first simulated schedule with its rate:
none is lost, and their times add to the simulated time.

`--monitor` streams from a free monitor instead of the checks, and reports the
rates and the lost samples. `/<n>` samples every n-th run of the schedule. An output
is `<instance>.<output>` or `@<var>`.

Prints one line per check and exits with 1 when a check fails. Standard library
only; the port is driven with termios, as pyserial is not required.
"""

import argparse
import binascii
import fractions
import hashlib
import importlib.util
import os
import random
import re
import select
import socket
import stat
import struct
import subprocess
import sys
import termios
import time
import zlib

FLAG, ESC = 0x7E, 0x7D
STUFFED = (0x7E, 0x7D, 0x17, 0x19)
MGMT, CAP, FILE, MONITOR, STATE, PARAM, SIM = range(7)
INVALID_CLASS, INVALID_OPERATION = 2, 3
TIMEOUT, TRIES = 1.0, 3
REFRESH = 1.0
CHECKSUM_RANGE = 65536
LOAD_COMPLETE = 1
LOAD_STOPPED_AT_LINE = 2
STATUS = ["OK", "INVALID", "NOT_FOUND", "EXISTS", "READ_ONLY", "DENIED", "BUSY", "NOT_OPEN", "RANGE", "TYPE",
          "CHECKSUM", "IO", "FULL", "NO_SESSION", "BLOCKED"]
RESET_CAUSES = {1: "power-on", 2: "brown-out", 3: "pin", 4: "software", 5: "watchdog"}
INVALID, NOT_FOUND, EXISTS, BUSY, NOT_OPEN, RANGE, NO_SESSION = 1, 2, 3, 6, 7, 8, 13
F_OPEN, F_CLOSE, F_RENAME, F_REMOVE, F_MKDIR = 2, 5, 6, 7, 8
VTYPE = {"float": 1, "bool": 2, "int": 3}
M_LIST, M_OPEN, M_SET_CHANNEL, M_START, M_STOP, M_FRAME = range(6)
M_FREE, M_RUNNING = 0, 2
S_GET_STATE, S_RUN_UNTIL, S_SET_INPUT, S_REACHED, S_SET_INPUT_BOOL = range(5)
M_FRAME_HEAD = 5
EXT_DIR = "/ext/nfcheck"
EXT_SIZE = 20000


class CheckError(Exception):
    pass


class Disconnected(CheckError):
    pass


def crc16(data):
    """CRC-16/IBM-3740 of section 4.1."""
    return binascii.crc_hqx(data, 0xFFFF)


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
    out = re.sub(rb"\x7d(.)", lambda m: bytes([m[1][0] ^ 0x20]), body, flags=re.DOTALL)
    if len(out) < 2 or crc16(out[:-2]) != (out[-2] << 8 | out[-1]):
        return None
    return out[:-2]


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


def status_name(status):
    return STATUS[status] if status < len(STATUS) else str(status)


def value_text(typ, raw):
    """Formats a `value` field (section 8.1)."""
    if typ == VTYPE["float"]:
        return f"{struct.unpack('>f', raw)[0]:.6g}"
    if typ == VTYPE["bool"]:
        return "true" if raw[3] else "false"
    return str(struct.unpack(">i", raw)[0])


def value_bytes(typ, text):
    if typ == "float":
        return struct.pack(">I", float32_bits(text))
    if typ == "bool":
        return struct.pack(">I", {"true": 1, "false": 0}[text])
    return struct.pack(">i", int(text, 0))


class Port:
    """A raw termios port: USB CDC without a baud rate, a serial adapter on a UART with one."""

    def __init__(self, path, baud):
        self.path = path
        self.baud = baud
        # USB CDC ignores the rate
        speed = getattr(termios, f"B{baud or 115200}", None)
        if speed is None:
            raise CheckError(f"Unknown baud rate {baud}")
        self.fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        attr = termios.tcgetattr(self.fd)
        attr[0] = 0
        attr[1] = 0
        attr[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
        attr[3] = 0
        attr[4] = attr[5] = speed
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

    def close_restart(self):
        """Closes the port of a device that restarts, over USB once it has left the bus."""
        self.close()
        if self.baud is None and not wait_port(self.path, True, 5):
            raise CheckError("Port stayed after reset")


class SocketPort:
    """The Unix stream socket of a process of the native target."""

    def __init__(self, path):
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        try:
            self.sock.connect(path)
        except OSError:
            self.sock.close()
            raise

    def close(self):
        self.sock.close()

    def write(self, data):
        self.sock.sendall(data)

    def read(self, timeout):
        if not select.select([self.sock], [], [], timeout)[0]:
            return b""
        data = self.sock.recv(65536)
        if not data:
            raise Disconnected("Socket closed by device")
        return data

    def close_restart(self):
        """Closes the socket of a process that restarts, once the process has closed its end."""
        self.sock.settimeout(5)
        try:
            while self.sock.recv(65536):
                pass
        except TimeoutError as err:
            raise CheckError("Socket stayed open after reset") from err
        except ConnectionError:
            pass
        finally:
            self.close()


def open_port(path, baud):
    return SocketPort(path) if stat.S_ISSOCK(os.stat(path).st_mode) else Port(path, baud)


def reopen_link(path, baud, timeout):
    """Opens the link of a restarted device, whose port or socket appears again within `timeout` seconds."""
    end = time.monotonic() + timeout
    while True:
        if not wait_port(path, False, max(end - time.monotonic(), 0)):
            raise CheckError("Port did not return")
        try:
            return Link(path, baud)
        except (ConnectionError, FileNotFoundError):
            # The socket file of the ended process stays until the new one listens
            time.sleep(0.05)


def restart(link):
    """Resets the device of a link. Returns a new link with an open session, and the identity after the load."""
    rsp = link.request(MGMT, 4)
    if rsp[:1] != b"\x00":
        raise CheckError(f"Result {rsp[0] if rsp else 'none'}")
    link.port.close_restart()
    if isinstance(link.port, Port) and wait_port(link.path, False, 20):
        time.sleep(0.5)
    path, baud = link.path, link.baud
    for attempt in range(1, 6):
        link = reopen_link(path, baud, 20)
        try:
            ident = session_identity(link.open_session())
            break
        except (ConnectionError, Disconnected):
            # The ended process can take the connection just before its socket closes
            link.port.close()
            if attempt == 5:
                raise
    return link, wait_load(link, ident)


def wait_load(link, ident):
    """Returns the identity of the device once its load has ended, for 5 s at most. File requests are BUSY before."""
    # The session information is from the first reply of a session
    for _ in range(50):
        if ident["load_state"] != 0:
            break
        time.sleep(0.1)
        ident = session_identity(link.open_session())
    return ident


class Link:
    """Sessions and requests of section 5 over a Port."""

    def __init__(self, path, baud=None):
        self.path = path
        self.baud = baud
        self.port = open_port(path, baud)
        self.buf = bytearray()
        self.seq = random.randrange(256)
        self.session = 0
        self.last = 0.0
        self.max_packet = 128
        self.info = None
        # The last request, for repeat()
        self.sent = b""
        # Takes the MONITOR FRAME packets, which arrive between any request and its response
        self.stream = None
        # Time of the last SIM REACHED packet, which arrives like a FRAME
        self.reached = None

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
                if not pkt:
                    continue
                if pkt[0] == MONITOR << 2 and pkt[1:2] == bytes([M_FRAME]):
                    if self.stream is not None:
                        self.stream.add(pkt[2:], at + 1)
                    continue
                if pkt[0] == SIM << 2 and pkt[1:2] == bytes([S_REACHED]) and len(pkt) == 10:
                    self.reached = struct.unpack(">Q", pkt[2:])[0]
                    continue
                yield pkt

    def transact(self, cls, op, payload, retries=TRIES):
        """Sends a request and returns the payload of its response."""
        self.sent = request_header(cls, op, self.next_seq()) + payload
        return self.exchange(self.sent, retries)

    def repeat(self):
        """Sends the last request again, byte for byte, and returns the payload of its response."""
        return self.exchange(self.sent)

    def exchange(self, req, retries=TRIES):
        """Sends the packet of a request and returns the payload of its response; the same bytes on each retry."""
        cls, op, seq = req[0] >> 2, req[1], req[2]
        for _ in range(retries):
            self.port.write(frame(req))
            for pkt in self.packets(TIMEOUT):
                if len(pkt) >= 3 and pkt[0] == (cls << 2 | 3) and pkt[1] == op and pkt[2] == seq:
                    if cls == MGMT and op == 0:
                        # Other requests do not keep the session open (section 5.5)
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
        if len(info) < 112 or info[0] != 1:
            raise CheckError(f"Invalid session information, {len(info)} B")
        self.max_packet = struct.unpack(">H", info[1:3])[0]
        self.info = info
        return info

    def refresh(self):
        """Refreshes the session 1 s after its last SESSION_ID."""
        if time.monotonic() - self.last > REFRESH:
            if self.transact(MGMT, 0, struct.pack(">I", self.session)):
                raise CheckError("Session restarted")

    def receive(self, timeout):
        """Takes the packets that arrive within `timeout` seconds, and keeps the session."""
        end = time.monotonic() + timeout
        while (left := end - time.monotonic()) > 0:
            self.refresh()
            for _ in self.packets(min(left, REFRESH / 4)):
                pass

    def request(self, cls, op, payload=b"", retries=TRIES):
        """A request of a session; refreshes the session 1 s after its last SESSION_ID."""
        self.refresh()
        return self.transact(cls, op, payload, retries)

    def call(self, cls, op, payload=b"", ok=(0,)):
        """A request whose response starts with a status; returns the payload after it."""
        rsp = self.request(cls, op, payload)
        if not rsp:
            raise CheckError("Empty response")
        if rsp[0] not in ok:
            raise CheckError(f"Status {status_name(rsp[0])} at {cls}/{op}")
        return rsp[0], rsp[1:]


class Stream:
    """The samples of one monitor from its START on, from the FRAME packets."""

    def __init__(self, index, channels):
        self.index = index
        self.channels = channels
        self.sample_size = 4 + 4 * channels
        self.frames = 0
        self.samples = 0
        self.bytes = 0
        # Number after the last sample received
        self.next = 0
        # Host time of the first and the last frame
        self.start = self.end = 0.0
        # Sum and largest of the times of samples without a gap before them, and their count
        self.time_sum = self.time_max = self.times = 0
        # Sum of all times, in the clock of the device
        self.elapsed = 0
        # (samples missing, time of the sample after them)
        self.gaps = []
        self.last = b""
        self.errors = []

    def add(self, payload, size):
        """Adds the payload of a FRAME that took `size` bytes on the link."""
        if len(payload) < M_FRAME_HEAD or payload[0] != self.index:
            self.errors.append(f"Unexpected frame, {len(payload)} B")
            return
        number = struct.unpack(">I", payload[1:M_FRAME_HEAD])[0]
        count, rest = divmod(len(payload) - M_FRAME_HEAD, self.sample_size)
        if count == 0 or rest:
            self.errors.append(f"Frame {number}: {len(payload)} B, {self.channels} channels")
            return
        if number < self.next:
            self.errors.append(f"Number {number} after {self.next - 1}")
            return
        for i in range(count):
            at = M_FRAME_HEAD + i * self.sample_size
            time_us = struct.unpack(">I", payload[at:at + 4])[0]
            self.elapsed += time_us
            if i == 0 and number > self.next:
                self.gaps.append((number - self.next, time_us))
            elif number + i > 0:
                self.times += 1
                self.time_sum += time_us
                self.time_max = max(self.time_max, time_us)
            elif time_us:
                self.errors.append(f"First time {time_us} us, expected 0")
        self.last = payload[-4 * self.channels:]
        self.next = number + count
        self.samples += count
        self.frames += 1
        self.bytes += size
        self.end = time.monotonic()
        self.start = self.start or self.end

    def period(self):
        """Mean time between samples in us, 0 without two consecutive samples."""
        return self.time_sum / self.times if self.times else 0

    def lost(self):
        """Returns the samples lost (in the device, on the link).

        The time after samples that the device dropped covers them; the time after a lost frame is one period.
        """
        device = link = 0
        period = self.period()
        for missing, time_us in self.gaps:
            dropped = min(max(round(time_us / period) - 1, 0), missing) if period else 0
            device += dropped
            link += missing - dropped
        return device, link

    def values(self, types):
        return [value_text(typ, self.last[4 * i:4 * i + 4]) for i, typ in enumerate(types)]


class Monitors:
    """The requests of the class MONITOR, section 7.4."""

    def __init__(self, link):
        self.link = link

    def status(self, op, payload):
        """Returns the status of a request alone."""
        return self.link.call(MONITOR, op, payload, ok=range(256))[0]

    def entry(self, index):
        """Returns (count, channels, buffer, state, name) of a monitor, or None after the last."""
        status, rsp = self.link.call(MONITOR, M_LIST, bytes([index]), ok=(0, NOT_FOUND))
        if status:
            return None
        if len(rsp) < 8:
            raise CheckError(f"LIST {index}: {len(rsp) + 1} B")
        return (*struct.unpack(">BBIB", rsp[:7]), rsp[7:].decode())

    def entries(self):
        entries = []
        while (entry := self.entry(len(entries))) is not None:
            entries.append(entry)
        return entries

    def open(self, index, decimation, schedule):
        """Returns the nominal period of the schedule in s."""
        _, rsp = self.link.call(MONITOR, M_OPEN, struct.pack(">BH", index, decimation) + schedule.encode())
        return struct.unpack(">f", rsp)[0]

    def set_channel(self, index, channel, output):
        """Returns the value type of the output."""
        status, rsp = self.link.call(MONITOR, M_SET_CHANNEL, bytes([index, channel]) + output.encode(),
                                     ok=(0, NOT_FOUND))
        if status:
            raise CheckError(f"Unknown output {output}")
        return rsp[0]

    def start(self, index, channels, kind=Stream):
        """Starts the stream and returns its Stream, or a `kind` derived from it."""
        stream = self.link.stream = kind(index, channels)
        self.link.call(MONITOR, M_START, bytes([index, channels]))
        return stream

    def stop(self, index):
        self.link.call(MONITOR, M_STOP, bytes([index]))


def schedules(link):
    """Returns [(name, runs, last period in us)] of STATE GET_SCHEDULE."""
    entries = []
    while True:
        status, rsp = link.call(STATE, 3, struct.pack(">H", len(entries)), ok=(0, NOT_FOUND))
        if status:
            return entries
        _, runs, period = struct.unpack(">HII", rsp[:10])
        entries.append((rsp[22:].decode(), runs, period))


def monitor_stream(link, target, outputs, seconds):
    """Streams the outputs and prints the rates; returns the exit status."""
    schedule, _, decimation = target.partition("/")
    if decimation and not (decimation.isdecimal() and 1 <= int(decimation) <= 65535):
        raise CheckError(f"Invalid decimation {decimation}, expected 1 to 65535")
    decimation = int(decimation or 1)
    link.open_session()
    mon = Monitors(link)
    free = [i for i, e in enumerate(mon.entries()) if e[3] == M_FREE and e[1] >= len(outputs)]
    if not free:
        raise CheckError(f"No free monitor with {len(outputs)} channels")
    index = free[0]
    names = [name for name, _, _ in schedules(link)]
    if schedule not in names:
        raise CheckError(f"Unknown schedule {schedule}, available: {' '.join(names) or 'none'}")
    nominal = mon.open(index, decimation, schedule)
    types = [mon.set_channel(index, i, output) for i, output in enumerate(outputs)]
    stream = mon.start(index, len(outputs))
    link.receive(seconds)
    mon.stop(index)
    if stream.errors:
        raise CheckError(f"{len(stream.errors)} bad frames, first: {stream.errors[0]}")
    if stream.frames < 2:
        raise CheckError(f"{stream.frames} frames in {seconds:g} s")
    # The first frame starts the interval: its samples are older
    span = stream.end - stream.start
    device, lost = stream.lost()
    print(f"monitor {index}, {schedule}/{decimation}, nominal {nominal * decimation * 1e6:.1f} us")
    print(f"{stream.frames} frames, {stream.samples} samples, {stream.bytes} B in {span:.2f} s")
    print(f"{(stream.frames - 1) / span:.1f} frames/s, "
          f"{stream.samples * (stream.frames - 1) / stream.frames / span:.1f} samples/s, "
          f"{stream.bytes * (stream.frames - 1) / stream.frames / span:.0f} B/s")
    print(f"time between samples: mean {stream.period():.1f} us, max {stream.time_max} us")
    print(f"lost samples: {device} in the device, {lost} on the link, {len(stream.gaps)} gaps")
    for output, text in zip(outputs, stream.values(types)):
        print(f"  {output} = {text}")
    return 0


def session_identity(info):
    """Returns the identity block of the session information."""
    block = info[3:]
    return {
        "load_state": block[0], "flags": block[1], "version": f"{block[3]}.{block[4]}",
        "build_id": bytes(block[5:5 + block[2]]), "commit": bytes(block[25:45]),
        "config": bytes(block[45:77]), "param": bytes(block[77:109]),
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
        ident = session_identity(info)
        self.ident = ident
        if ident["load_state"] != self.state:
            raise CheckError(f"Load state {ident['load_state']}, expected {self.state}")
        if not ident["flags"] & 4:
            raise CheckError("Digest flag bit 2 clear")
        dirty = "dirty" if ident["flags"] & 2 else "clean"
        commit = ident["commit"].hex()[:7] if ident["flags"] & 1 else "none"
        return (f"protocol {info[0]}, max packet {self.link.max_packet}, firmware {ident['version']}, "
                f"commit {commit} {dirty}, {self.outcome_text}")

    def check_repeated_session(self):
        """The repeated opening gets the session information again (section 5.7), and a refresh none."""
        link = self.link
        info = link.open_session()
        if link.repeat() != info:
            raise CheckError("Repeated opening: other reply")
        if link.transact(MGMT, 0, struct.pack(">I", link.session)):
            raise CheckError("Refresh: session information")
        if link.repeat():
            raise CheckError("Repeated refresh: session information")

    def check_config_digest(self):
        if self.ident["config"] != hashlib.sha256(self.stream).digest():
            raise CheckError(f"Device {self.ident['config'].hex()[:16]}, deployment "
                             f"{hashlib.sha256(self.stream).hexdigest()[:16]}")
        return self.ident["config"].hex()[:16]

    def check_load(self):
        _, rsp = self.link.call(STATE, 1)
        stages, line = struct.unpack(">HI", rsp[1:7])
        if rsp[0] != self.state:
            raise CheckError(f"State {rsp[0]}, expected {self.state}, line {line}, {rsp[7:]!r}")
        if self.state == LOAD_COMPLETE:
            return f"stages started: {stages}"
        path, _, reason = rsp[7:].partition(b"\0")
        want = self.outcome.path
        if line != 0 or path.decode(errors="replace") != want:
            raise CheckError(f"Stopped at {path.decode(errors='replace')} line {line}, expected {want} line 0")
        return f"stages started: {stages}, stopped at {want}, line 0, {reason.decode(errors='replace')}"

    def check_health(self):
        _, rsp = self.link.call(STATE, 2)
        up, size, used, cause = struct.unpack(">IIIB", rsp[:13])
        if not 0 < used < size:
            raise CheckError(f"Heap {used}/{size}")
        return f"uptime {up} ms, heap {used}/{size}, reset {RESET_CAUSES.get(cause, 'unknown')}"

    def check_cap(self):
        rsp = self.link.request(CAP, 0)
        rs, pp, md, mhz = struct.unpack(">HHHH", rsp[:8])
        # A process has no clock of its own to report
        if not (rs and pp and md and (mhz or isinstance(self.link.port, SocketPort))):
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

    def expected_monitors(self):
        """Returns [(name, channels, buffer)] of the `monitor` lines of the deployment."""
        lines = [line.split(" ") for line in self.stream.decode().splitlines()]
        return [("" if w[1] == "-" else w[1], int(w[3]), int(w[4]) // 4 * 4)
                for w in lines if w[0] == "mod" and w[2] == "monitor"]

    def check_monitor(self):
        want = self.expected_monitors()
        if not want:
            return "skipped, no monitor line"
        link = self.link
        mon = Monitors(link)
        got = mon.entries()
        if [(e[4], e[1], e[2]) for e in got] != want or any(e[0] != len(want) for e in got):
            raise CheckError(f"LIST {got}, deployment {want}")
        if any(e[3] != M_FREE for e in got):
            raise CheckError(f"Monitor in use: {got}")
        try:
            self.monitor_statuses(mon, len(got))
            detail = self.monitor_frames(mon, got[0][1])
        finally:
            link.stream = None
            mon.stop(0)
        return f"{len(got)} monitors, {detail}"

    def monitor_expect(self, mon, op, payload, status, what):
        got = mon.status(op, payload)
        if got != status:
            raise CheckError(f"{what}: status {status_name(got)}, expected {status_name(status)}")

    def monitor_statuses(self, mon, count):
        """The error statuses that need no schedule."""
        for op, payload, status, what in (
                (M_LIST, b"", INVALID, "LIST without index"),
                (M_LIST, bytes([count]), NOT_FOUND, "LIST after the last"),
                (M_OPEN, b"\0\0", INVALID, "OPEN of 2 bytes"),
                (M_OPEN, struct.pack(">BH", 0, 1) + b"no such sch", NOT_FOUND, "OPEN of unknown schedule"),
                (M_SET_CHANNEL, b"\0\0no_such.out", NOT_FOUND, "SET_CHANNEL of unknown output"),
                (M_START, b"\0\1", NOT_OPEN, "START without OPEN"),
                (M_STOP, bytes([count]), NOT_FOUND, "STOP after the last"),
                (M_STOP, b"\0", 0, "STOP of free monitor")):
            self.monitor_expect(mon, op, payload, status, what)
        self.link.transact(MGMT, 0, struct.pack(">I", 0))
        rsp = self.link.transact(MONITOR, M_STOP, b"\0")
        if rsp != bytes([NO_SESSION]):
            raise CheckError(f"STOP without session: {rsp.hex()}, expected status NO_SESSION")
        self.link.open_session()

    def running_schedule(self):
        """Returns (name, period in us) of the fastest schedule that runs, or None."""
        before = {name: runs for name, runs, _ in schedules(self.link)}
        time.sleep(0.5)
        running = [(period, name) for name, runs, period in schedules(self.link)
                   if runs >= before.get(name, runs) + 2 and period]
        return min(running)[::-1] if running else None

    def monitor_frames(self, mon, channels_max):
        """Streams parameters from monitor 0, at 1 kHz at most, and checks the frames."""
        link = self.link
        names = [p[0] for p in self.params][:min(channels_max, 4)]
        found = self.running_schedule()
        if found is None or not names:
            return "statuses only, no schedule runs" if names else "statuses only, no parameters"
        schedule, period = found
        count = len(names)
        decimation = min(-(-1000 // period), 65535)
        want = b""
        for name in names:
            want += link.call(PARAM, 2, name.encode())[1][1:5]

        def begin():
            mon.open(0, decimation, schedule)
            self.monitor_expect(mon, M_START, bytes([0, count]), RANGE, "START without channels")
            for i, name in enumerate(names):
                mon.set_channel(0, i, "@" + name)
            return mon.start(0, count)

        self.monitor_expect(mon, M_OPEN, struct.pack(">BH", 0, 0) + schedule.encode(), RANGE, "OPEN, decimation 0")
        stream = begin()
        link.receive(1.0)
        self.monitor_expect(mon, M_SET_CHANNEL, b"\0\0@" + names[0].encode(), BUSY, "SET_CHANNEL while streaming")
        self.monitor_expect(mon, M_START, bytes([0, count + 1]), BUSY, "START of another count")
        # A stream that starts anew repeats its numbers, which Stream.add() reports
        self.monitor_expect(mon, M_START, bytes([0, count]), 0, "Repeated START")
        if mon.entry(0)[3] != M_RUNNING:
            raise CheckError(f"State {mon.entry(0)[3]} while streaming")
        link.receive(1.0)
        mon.stop(0)
        self.monitor_silent(stream, "STOP")
        if mon.entry(0)[3] != M_FREE:
            raise CheckError(f"State {mon.entry(0)[3]} after STOP")
        if stream.errors:
            raise CheckError(f"{len(stream.errors)} bad frames, first: {stream.errors[0]}")
        if stream.samples < 2:
            raise CheckError(f"{stream.samples} samples of {schedule}/{decimation} in 2 s")
        if stream.gaps:
            raise CheckError(f"{sum(g[0] for g in stream.gaps)} samples lost at {stream.period():.0f} us")
        if stream.last != want:
            raise CheckError(f"Values {stream.last.hex()}, PARAM GET {want.hex()}")
        span = (stream.end - stream.start) * 1e6
        if abs(stream.elapsed - span) > 0.1 * span + 150000:
            raise CheckError(f"Times add to {stream.elapsed} us, host measured {span:.0f}")

        # The end of the session stops the stream too
        stream = begin()
        link.receive(0.2)
        link.open_session()
        self.monitor_silent(stream, "the end of the session")
        if mon.entry(0)[3] != M_FREE:
            raise CheckError("Not free after the end of the session")
        return f"{count} channels of {schedule}/{decimation}, {stream.period():.0f} us"

    def monitor_silent(self, stream, what):
        frames = stream.frames
        self.link.receive(0.3)
        if stream.frames != frames:
            raise CheckError(f"{stream.frames - frames} frames after {what}")

    def expected_schedules(self):
        """Returns [(schedule, frequency)] of the `sch_sim` lines of the deployment."""
        lines = [line.split(" ") for line in self.stream.decode().splitlines()]
        return [(w[3], int(w[4])) for w in lines if w[0] == "mod" and w[2] == "sch_sim"]

    def expected_pauses(self, schedule):
        """Returns [(after, until)] in us of the `sch_sim_pause` lines of a schedule."""
        lines = [line.split(" ") for line in self.stream.decode().splitlines()]
        return [(int(w[4]), int(w[5])) for w in lines if w[0] == "mod" and w[2:4] == ["sch_sim_pause", schedule]]

    def sim_expect(self, op, payload, status, what):
        got = self.link.call(SIM, op, payload, ok=range(256))[0]
        if got != status:
            raise CheckError(f"{what}: status {status_name(got)}, expected {status_name(status)}")

    def sim_state(self):
        """Returns (time in us, running)."""
        _, rsp = self.link.call(SIM, S_GET_STATE)
        return struct.unpack(">QB", rsp)

    def check_sim(self):
        want = self.expected_schedules()
        if not want:
            return "skipped, no sch_sim line"
        link = self.link
        now, running = self.sim_state()
        if running:
            raise CheckError("Simulation runs before RUN_UNTIL")
        end = now + 1000000
        self.sim_expect(S_GET_STATE, b"x", INVALID, "GET_STATE of 1 byte")
        self.sim_expect(S_RUN_UNTIL, b"\0" * 7, INVALID, "RUN_UNTIL of 7 bytes")
        self.sim_expect(S_SET_INPUT, b"\0\0\0\0no such input", NOT_FOUND, "SET_INPUT of unknown name")
        self.sim_expect(S_SET_INPUT_BOOL, b"\0\0\0\0no such input", NOT_FOUND, "SET_INPUT_BOOL of unknown name")
        self.sim_expect(S_SET_INPUT_BOOL, b"\0\0\0\2no such input", INVALID, "SET_INPUT_BOOL of 2")
        if now:
            self.sim_expect(S_RUN_UNTIL, struct.pack(">Q", now - 1), RANGE, "RUN_UNTIL of passed time")
        mon = Monitors(link)
        schedule, frequency = want[0]
        streams = bool(self.params) and any(e[3] == M_FREE for e in mon.entries()[:1])
        if streams:
            mon.open(0, 1, schedule)
            mon.set_channel(0, 0, "@" + self.params[0][0])
            stream = mon.start(0, 1)
        try:
            link.reached = None
            self.sim_expect(S_RUN_UNTIL, struct.pack(">Q", end), 0, "RUN_UNTIL")
            limit = time.monotonic() + 30
            while link.reached is None:
                if time.monotonic() > limit:
                    raise CheckError("No REACHED within 30 s")
                link.receive(0.02)
            if link.reached != end or self.sim_state() != (end, 0):
                raise CheckError(f"Reached {link.reached}, state {self.sim_state()}, expected {end}")
            if not streams:
                return f"{end - now} us"
            # A frame that is not full follows after about 50 ms
            link.receive(0.3)
        finally:
            if streams:
                link.stream = None
                mon.stop(0)

        def due(start, stop):
            """Returns the number of runs due from start on and before stop."""
            return max(-(-stop * frequency // 1000000) - -(-start * frequency // 1000000), 0)

        # The pauses do not overlap
        count = due(now, end) - sum(due(max(after, now), min(until, end))
                                    for after, until in self.expected_pauses(schedule))
        if stream.errors or stream.gaps or stream.samples != count:
            raise CheckError(f"{stream.samples} samples, {len(stream.gaps)} gaps, {len(stream.errors)} errors, "
                             f"expected {count}")
        return f"{end - now} us, {count} samples of {schedule}"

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

    def repeated(self, op, payload, anew):
        """Sends a FILE request twice with the same bytes, for OK both times, then anew for the status `anew`."""
        self.link.call(FILE, op, payload)
        if (rsp := self.link.repeat()) != b"\0":
            raise CheckError(f"Repeated {FILE}/{op}: response {rsp.hex()}, expected 00")
        self.link.call(FILE, op, payload, ok=(anew,))

    def check_ext_repeat(self):
        """The requests that would fail when executed twice get the stored reply (section 5.7)."""
        link = self.link
        sub, old, new, *rest = (f"{EXT_DIR}/{name}".encode()
                                for name in ("repeat", "repeat.old", "repeat.new", "data.tmp", "data.bin"))

        def clean():
            link.call(FILE, F_CLOSE)
            for path in (sub, old, new, *rest, EXT_DIR.encode()):
                link.call(FILE, F_REMOVE, path, ok=(0, NOT_FOUND))

        # Files of an interrupted check, also of check_ext_write(), would change the statuses
        clean()
        try:
            self.repeated(F_MKDIR, EXT_DIR.encode(), EXISTS)
            self.repeated(F_MKDIR, sub, EXISTS)
            link.call(FILE, F_OPEN, b"\x01" + old)
            link.call(FILE, F_CLOSE)
            self.repeated(F_RENAME, b"\0" + old + b"\0" + new, NOT_FOUND)
            self.repeated(F_REMOVE, new, NOT_FOUND)
            self.repeated(F_REMOVE, sub, NOT_FOUND)
        finally:
            clean()
        return "MKDIR, RENAME, REMOVE"

    def check_reset(self):
        self.link, ident = restart(self.link)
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
        self.link = Link(args.port, args.baud)
        try:
            self.run("session and identity", self.check_session)
            self.run("repeated SESSION_ID", self.check_repeated_session)
            self.run("config digest", self.check_config_digest)
            self.run("STATE GET_LOAD", self.check_load)
            self.run("STATE GET_HEALTH", self.check_health)
            self.run("CAP GET_INFO", self.check_cap)
            self.run("FILE LIST", self.check_list)
            self.run("/int files", self.check_int_files)
            self.run("PARAM LIST and GET", self.check_params)
            self.run("PARAM GET_DIGEST", self.check_param_digest)
            self.run("PARAM SET test_kp", self.check_param_set)
            self.run("MONITOR", self.check_monitor)
            self.run("SIM", self.check_sim)
            if args.ext is not None:
                self.run("/ext files", self.check_ext_files)
            if args.ext_write:
                self.run("/ext write", self.check_ext_write)
                self.run("/ext repeated requests", self.check_ext_repeat)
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
    """Checks the codecs against the examples of the specification (E1, E2 header, E31, E34, E46)."""
    assert crc16(b"123456789") == 0x29B1
    assert crc32(b"123456789") == 0xCBF43926
    assert frame(bytes.fromhex("047d7e03171908")) == bytes.fromhex("047d5d7d5e037d377d39088c357e")
    assert frame(bytes.fromhex("02000112" "34abcd")) == bytes.fromhex("02000112" "34abcd1db37e")
    assert unframe(bytes.fromhex("047d5d7d5e037d377d39088c35")) == bytes.fromhex("047d7e03171908")
    assert unframe(bytes.fromhex("0200017d7e")) is None
    assert request_header(MGMT, 0, 1) + struct.pack(">I", 0x1234ABCD) == bytes.fromhex("02000112" "34abcd")
    assert request_header(FILE, 9, 17) == bytes.fromhex("0a0911")
    kp = [("kp", 1, struct.pack(">f", 1.5), b"", b""), ("count", 3, struct.pack(">i", 3), b"", b""),
          ("armed", 2, struct.pack(">I", 0), b"", b"")]
    assert param_digest(kp).hex() == "e5e9f8ebae8be7563acab214e4591eb48e4381c646f8253764198a8274f3585b"
    assert param_digest([]).hex() == hashlib.sha256(b"").hexdigest()
    ident = session_identity(bytes([1, 0, 0, 1, 5, 2, 0, 1]) + b"\x10\x11".ljust(20, b"\0") + b"c" * 20 + b"d" * 32 + b"p" * 32)
    assert (ident["version"], ident["build_id"], ident["commit"]) == ("0.1", b"\x10\x11", b"c" * 20)
    assert (ident["config"], ident["param"]) == (b"d" * 32, b"p" * 32)
    # E46: two samples of a float and a bool, the second without a gap
    pkt = unframe(bytes.fromhex("0c0500000003e8000000fa3fc0000000000001000000fbbf000000000000009d28"))
    stream = Stream(0, 2)
    stream.next = 1000
    stream.add(pkt[2:], 34)
    assert (stream.samples, stream.next, stream.gaps, stream.errors) == (2, 1002, [], [])
    assert stream.values([1, 2]) == ["-0.5", "false"]
    # 3 samples that the device dropped, then a frame of 2 lost on the link, then a repeated number
    for number, time_us in ((1002, 250), (1006, 1000), (1009, 250), (1009, 250)):
        stream.add(struct.pack(">BIIII", 0, number, time_us, 0, 0), 20)
    assert stream.lost() == (3, 2) and len(stream.errors) == 1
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
    parser.add_argument("--baud", type=int)
    parser.add_argument("--deployment")
    parser.add_argument("--ext")
    parser.add_argument("--ext-write", action="store_true")
    parser.add_argument("--reset", action="store_true")
    parser.add_argument("--monitor", nargs="+", metavar=("SCHEDULE", "OUTPUT"))
    parser.add_argument("--seconds", type=float, default=5.0)
    parser.add_argument("--selftest", action="store_true")
    args = parser.parse_args(argv[1:])
    if args.selftest:
        return selftest()
    if args.monitor:
        if not args.port or len(args.monitor) < 2:
            parser.error("--monitor needs --port, a schedule and an output")
        try:
            link = Link(args.port, args.baud)
            try:
                return monitor_stream(link, args.monitor[0], args.monitor[1:], args.seconds)
            finally:
                link.close()
        except (CheckError, OSError) as err:
            print(f"[check error]: {err}", file=sys.stderr)
            return 1
    if not args.port or not args.deployment:
        parser.error("--port and --deployment are required")
    try:
        return Checker(args).main()
    except CheckError as err:
        print(f"[check error]: {err}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
