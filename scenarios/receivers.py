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

"""The frames with channels that receivers send, from the descriptions of their protocols.

CRSF is https://github.com/tbs-fpv/tbs-crsf-spec, crsf.md at a73f7dc. FPort is "F.PORT PROTOCOL (without PhyId)" V2.1 of
FrSky, which refers to SBUS for the channels and flags.
"""

CHANNELS = 16
# Each channel is a number of 11 bits, the same in both protocols. Full travel is 819 on both sides of the centre
CENTRE = 992
TRAVEL = 819

CRSF_SYNC = 0xC8
CRSF_CHANNELS = 0x16
CRSF_POLYNOMIAL = 0xD5

FPORT_BOUNDARY = 0x7E
FPORT_ESCAPE = 0x7D
FPORT_CONTROL = 0x00
# Flag of SBUS
FPORT_FAILSAFE = 0x08


def raw_channels(values):
    """Returns the numbers of all channels. `values` has those that are not in the centre, from -1 to 1 by number."""
    raw = [CENTRE] * CHANNELS
    for channel, value in values.items():
        assert 1 <= channel <= CHANNELS, f"Unknown channel {channel}"
        assert -1 <= value <= 1, f"Invalid value {value:g}, expected -1 to 1"
        raw[channel - 1] = CENTRE + round(value * TRAVEL)
    return raw


def pack(raw):
    """Packs the numbers without a gap, the first one in the lowest bits."""
    return sum(number << 11 * i for i, number in enumerate(raw)).to_bytes(22, "little")


def crsf_crc(data):
    crc = 0
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = (crc << 1 ^ CRSF_POLYNOMIAL if crc & 0x80 else crc << 1) & 0xFF
    return crc


def crsf_frame(kind, payload):
    data = bytes([kind]) + payload
    return bytes([CRSF_SYNC, len(data) + 1]) + data + bytes([crsf_crc(data)])


def crsf_channels(raw):
    return crsf_frame(CRSF_CHANNELS, pack(raw))


def fport_channels(raw, flags=0, rssi=100):
    data = bytes([FPORT_CONTROL]) + pack(raw) + bytes([flags, rssi])
    data = bytes([len(data)]) + data
    # The sum with the checksum is 0xff, with each carry added again
    total = sum(data)
    while total > 0xFF:
        total = (total & 0xFF) + (total >> 8)
    data += bytes([0xFF - total])
    stuffed = b"".join(bytes([FPORT_ESCAPE, byte ^ 0x20]) if byte in (FPORT_BOUNDARY, FPORT_ESCAPE) else bytes([byte]) for byte in data)
    return bytes([FPORT_BOUNDARY]) + stuffed + bytes([FPORT_BOUNDARY])
