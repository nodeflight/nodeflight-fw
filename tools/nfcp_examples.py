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

"""Generates the example packets of docs/nfcp-specification.md: unframed, with CRC, and framed.

Independent of the firmware sources: CRC, stuffing and layouts follow the specification text.
Usage: tools/nfcp_examples.py [--c]   (--c prints C arrays for the native test)
"""

import hashlib
import struct
import sys
import zlib

FLAG, ESC = 0x7E, 0x7D
STUFFED = (0x7E, 0x7D, 0x17, 0x19)


def crc16(data):
    crc = 0xFFFF
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) if crc & 0x8000 else (crc << 1)
            crc &= 0xFFFF
    return crc


def with_crc(pkt):
    c = crc16(pkt)
    return pkt + bytes([c >> 8, c & 0xFF])


def stuff(data):
    out = bytearray()
    for b in data:
        if b in STUFFED:
            out += bytes([ESC, b ^ 0x20])
        else:
            out.append(b)
    out.append(FLAG)
    return bytes(out)


def frame(pkt):
    return stuff(with_crc(pkt))


def hdr(cls, op, seq=None, resp=False):
    if seq is None:
        return bytes([cls << 2, op])
    return bytes([cls << 2 | 2 | (1 if resp else 0), op, seq])


MGMT, CAP, FILE, MONITOR, STATE, PARAM, SIM = range(7)

SESSION = 0x1234ABCD
BUILD_ID = bytes(range(0x10, 0x24))  # 20 bytes
COMMIT = bytes.fromhex("e9b8b8853e578bbf5937cb75c483d05789c315a1")
VERSION = bytes([0, 1])  # of the firmware: 0.1
CONFIG_DIGEST = hashlib.sha256(b"per console host_stdio\n").digest()


def identity_block(load_state=1, flags=0x05, build_id=BUILD_ID, commit=COMMIT, cfg=CONFIG_DIGEST,
                   par=hashlib.sha256(b"").digest()):
    return (bytes([load_state, flags, len(build_id)]) + VERSION + build_id.ljust(20, b"\0") + commit + cfg + par)


def param_digest(params):
    """params: list of (name, type, value bytes)"""
    h = hashlib.sha256()
    for name, typ, val in sorted(params, key=lambda p: p[0].encode()):
        h.update(name.encode() + b"\0" + bytes([typ]) + val)
    return h.digest()


u8 = lambda v: struct.pack(">B", v)
u16 = lambda v: struct.pack(">H", v)
u32 = lambda v: struct.pack(">I", v)
u64 = lambda v: struct.pack(">Q", v)
i32 = lambda v: struct.pack(">i", v)
f32 = lambda v: struct.pack(">f", v)

boot_chunk = b"per ser_usb usb_vcp\nvar nfcp_lock bool false\nmod - nfcp ser_usb @nfcp_lock\n"

EXAMPLES = [
    ("session_req", "MGMT SESSION_ID request, seq 1, session 0x1234abcd",
     hdr(MGMT, 0, 1) + u32(SESSION)),
    ("session_resp", "MGMT SESSION_ID response, first reply of the session",
     hdr(MGMT, 0, 1, True) + u8(1) + u16(128) + identity_block()),
    ("session_refresh_req", "MGMT SESSION_ID request, seq 2, same session",
     hdr(MGMT, 0, 2) + u32(SESSION)),
    ("session_refresh_resp", "MGMT SESSION_ID response, refresh",
     hdr(MGMT, 0, 2, True)),
    ("session_close_req", "MGMT SESSION_ID request, seq 3, session 0 (close)",
     hdr(MGMT, 0, 3) + u32(0)),
    ("session_close_resp", "MGMT SESSION_ID response, close",
     hdr(MGMT, 0, 3, True)),
    ("log_message", "MGMT LOG_MESSAGE information packet",
     hdr(MGMT, 1) + u8(0) + b"main\tload: complete"),
    ("invalid_class_req", "Request of class 63, op 0, seq 4",
     hdr(63, 0, 4)),
    ("invalid_class", "MGMT INVALID_CLASS information packet, the answer to it",
     hdr(MGMT, 2) + hdr(63, 0, 4)),
    ("cap_info_req", "CAP GET_INFO request, seq 5",
     hdr(CAP, 0, 5)),
    ("cap_info_resp", "CAP GET_INFO response",
     hdr(CAP, 0, 5, True) + u16(162) + u16(191) + u16(15) + u16(216) + b"nodeflight-stm32f722xe"),
    ("cap_module_req", "CAP GET_MODULE request, seq 6, module 2, field 1 (argument), index 0",
     hdr(CAP, 3, 6) + u16(2) + u8(1) + u16(0)),
    ("cap_module_resp", "CAP GET_MODULE response: argument `serial` of `fport`, normal, peripheral of type serial",
     hdr(CAP, 3, 6, True) + u16(2) + u8(1) + u16(0) + u8(0) + u8(0) + u8(2) + b"serial"),
    ("state_load_req", "STATE GET_LOAD request, seq 7",
     hdr(STATE, 1, 7)),
    ("state_load_resp", "STATE GET_LOAD response: stopped at /ext/nf/main.nfnet:12 after one started stage",
     hdr(STATE, 1, 7, True) + u8(0) + u8(2) + u16(1) + u32(12) + b"/ext/nf/main.nfnet\0Unknown type foo"),
    ("state_sched_req", "STATE GET_SCHEDULE request, seq 8, index 0",
     hdr(STATE, 3, 8) + u16(0)),
    ("state_sched_resp", "STATE GET_SCHEDULE response: schedule `ctrl`",
     hdr(STATE, 3, 8, True) + u8(0) + u16(1) + u32(4000) + u32(1000) + u32(1012) + u32(37) + u32(52) + b"ctrl"),
    ("file_open_req", "FILE OPEN request, seq 9, read /int/boot.nfnet",
     hdr(FILE, 2, 9) + u8(0) + b"/int/boot.nfnet"),
    ("file_open_resp", "FILE OPEN response: 75 bytes",
     hdr(FILE, 2, 9, True) + u8(0) + u32(len(boot_chunk))),
    ("file_read_req", "FILE READ request, seq 10, offset 0, length 112",
     hdr(FILE, 3, 10) + u32(0) + u16(112)),
    ("file_read_resp", "FILE READ response: 75 bytes, the end of the file",
     hdr(FILE, 3, 10, True) + u8(0) + u32(zlib.crc32(boot_chunk)) + boot_chunk),
    ("file_write_req", "FILE WRITE request, seq 11, offset 0, data `sch ctrl 1\\n`",
     hdr(FILE, 4, 11) + u32(0) + u32(zlib.crc32(b"sch ctrl 1\n")) + b"sch ctrl 1\n"),
    ("file_write_resp", "FILE WRITE response",
     hdr(FILE, 4, 11, True) + u8(0)),
    ("file_rename_req", "FILE RENAME request, seq 12, /ext/nf/main.tmp to /ext/nf/main.nfnet, replacing it",
     hdr(FILE, 6, 12) + u8(1) + b"/ext/nf/main.tmp\0/ext/nf/main.nfnet"),
    ("file_open_ro_req", "FILE OPEN request, seq 13, write /int/boot.nfnet",
     hdr(FILE, 2, 13) + u8(1) + b"/int/boot.nfnet"),
    ("file_open_ro_resp", "FILE OPEN response: READ_ONLY",
     hdr(FILE, 2, 13, True) + u8(4)),
    ("param_set_req", "PARAM SET request, seq 14, `kp` float 1.5",
     hdr(PARAM, 3, 14) + u8(1) + f32(1.5) + b"kp"),
    ("param_set_resp", "PARAM SET response: `kp` is 1.5",
     hdr(PARAM, 3, 14, True) + u8(0) + u8(1) + f32(1.5)),
    ("param_set_range_req", "PARAM SET request, seq 15, `count` int -7",
     hdr(PARAM, 3, 15) + u8(3) + i32(-7) + b"count"),
    ("param_set_range_resp", "PARAM SET response: RANGE",
     hdr(PARAM, 3, 15, True) + u8(8)),
    ("reset_req", "MGMT RESET request, seq 16",
     hdr(MGMT, 4, 16)),
    ("reset_resp", "MGMT RESET response: the device restarts",
     hdr(MGMT, 4, 16, True) + u8(0)),
    ("reset_no_session_resp", "MGMT RESET response: no session",
     hdr(MGMT, 4, 16, True) + u8(1)),
    ("file_checksum_req", "FILE CHECKSUM request, seq 17, offset 0, length 65536, /int/boot.nfnet",
     hdr(FILE, 9, 17) + u32(0) + u32(65536) + b"/int/boot.nfnet"),
    ("file_checksum_resp", "FILE CHECKSUM response: 75 bytes covered, the whole file",
     hdr(FILE, 9, 17, True) + u8(0) + u32(len(boot_chunk)) + u32(zlib.crc32(boot_chunk))),
    ("file_export_req", "FILE EXPORT request, seq 18, volume ext",
     hdr(FILE, 10, 18) + b"ext"),
    ("file_export_resp", "FILE EXPORT response",
     hdr(FILE, 10, 18, True) + u8(0)),
    ("monitor_list_req", "MONITOR LIST request, seq 19, index 0",
     hdr(MONITOR, 0, 19) + u8(0)),
    ("monitor_list_resp", "MONITOR LIST response: `mon_fast`, free",
     hdr(MONITOR, 0, 19, True) + u8(0) + u8(2) + u8(16) + u32(8192) + u8(0) + b"mon_fast"),
    ("monitor_open_req", "MONITOR OPEN request, seq 20, monitor 0, every 2nd run of `fast`",
     hdr(MONITOR, 1, 20) + u8(0) + u16(2) + b"fast"),
    ("monitor_open_resp", "MONITOR OPEN response: 8 kHz",
     hdr(MONITOR, 1, 20, True) + u8(0) + f32(1 / 8000)),
    ("monitor_channel_req", "MONITOR SET_CHANNEL request, seq 21, monitor 0, channel 0, `gyro.gyro_x`",
     hdr(MONITOR, 2, 21) + u8(0) + u8(0) + b"gyro.gyro_x"),
    ("monitor_channel_resp", "MONITOR SET_CHANNEL response: float",
     hdr(MONITOR, 2, 21, True) + u8(0) + u8(1)),
    ("monitor_start_req", "MONITOR START request, seq 23, monitor 0, 2 channels",
     hdr(MONITOR, 3, 23) + u8(0) + u8(2)),
    ("monitor_start_resp", "MONITOR START response",
     hdr(MONITOR, 3, 23, True) + u8(0)),
    ("monitor_frame", "MONITOR FRAME information packet: samples 1000 and 1001 of monitor 0",
     hdr(MONITOR, 5) + u8(0) + u32(1000) + u32(250) + f32(1.5) + u32(1) + u32(251) + f32(-0.5) + u32(0)),
    ("monitor_stop_req", "MONITOR STOP request, seq 24, monitor 0",
     hdr(MONITOR, 4, 24) + u8(0)),
    ("monitor_stop_resp", "MONITOR STOP response",
     hdr(MONITOR, 4, 24, True) + u8(0)),
    ("sim_input_req", "SIM SET_INPUT request, seq 25, `setpoint` 1.0",
     hdr(SIM, 2, 25) + f32(1.0) + b"setpoint"),
    ("sim_input_resp", "SIM SET_INPUT response",
     hdr(SIM, 2, 25, True) + u8(0)),
    ("sim_run_req", "SIM RUN_UNTIL request, seq 26, to 2.5 s",
     hdr(SIM, 1, 26) + u64(2500000)),
    ("sim_run_resp", "SIM RUN_UNTIL response: the simulation runs",
     hdr(SIM, 1, 26, True) + u8(0)),
    ("sim_reached", "SIM REACHED information packet: 2.5 s",
     hdr(SIM, 3) + u64(2500000)),
    ("sim_state_req", "SIM GET_STATE request, seq 27",
     hdr(SIM, 0, 27)),
    ("sim_state_resp", "SIM GET_STATE response: 2.5 s, not running",
     hdr(SIM, 0, 27, True) + u8(0) + u64(2500000) + u8(0)),
    ("bootloader_req", "MGMT BOOTLOADER request, seq 28",
     hdr(MGMT, 5, 28)),
    ("bootloader_resp", "MGMT BOOTLOADER response: the boot loader starts",
     hdr(MGMT, 5, 28, True) + u8(0)),
    ("bootloader_unsupported_resp", "MGMT BOOTLOADER response: not supported",
     hdr(MGMT, 5, 28, True) + u8(3)),
    ("bootloader_unknown_info", "MGMT INVALID_OPERATION information packet, the reply of an older firmware to E56",
     hdr(MGMT, 3) + hdr(MGMT, 5, 28)),
    ("sim_input_bool_req", "SIM SET_INPUT_BOOL request, seq 29, `arm` true",
     hdr(SIM, 4, 29) + u32(1) + b"arm"),
    ("sim_input_bool_resp", "SIM SET_INPUT_BOOL response",
     hdr(SIM, 4, 29, True) + u8(0)),
]


def hexs(b):
    return " ".join(f"{x:02x}" for x in b)


def wrap(b, width=16):
    return "\n".join(hexs(b[i:i + width]) for i in range(0, len(b), width))


def main():
    assert crc16(b"123456789") == 0x29B1
    assert zlib.crc32(b"123456789") == 0xCBF43926
    assert frame(bytes.fromhex("047d7e03171908")) == bytes.fromhex("047d5d7d5e037d377d39088c357e")
    if "--c" in sys.argv:
        for name, desc, pkt in EXAMPLES:
            fr = frame(pkt)
            print(f"/* {desc} */")
            print(f"static const uint8_t ex_{name}[] = {{{', '.join(f'0x{x:02x}' for x in pkt)}}};")
            print(f"static const uint8_t ex_{name}_framed[] = {{{', '.join(f'0x{x:02x}' for x in fr)}}};")
        return
    if "--digest" in sys.argv:
        p = [("kp", 1, f32(1.5)), ("count", 3, i32(3)), ("armed", 2, u32(0))]
        print(hexs(b"".join(n.encode() + b"\0" + bytes([t]) + v for n, t, v in sorted(p, key=lambda x: x[0].encode()))))
        print(param_digest(p).hex())
        print(hashlib.sha256(b"").hexdigest())
        print("config", CONFIG_DIGEST.hex())
        return
    for n, (name, desc, pkt) in enumerate(EXAMPLES, 1):
        print(f"#### E{n}. {desc}\n")
        print("```")
        print("Packet:")
        print(wrap(pkt))
        c = crc16(pkt)
        print(f"CRC: {c >> 8:02x} {c & 0xff:02x}")
        print("Frame:")
        print(wrap(frame(pkt)))
        print("```\n")


if __name__ == "__main__":
    main()
