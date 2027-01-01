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

"""The steps of a device on the serial port `host_tty_loop`, in scenarios with the tag `@real_time`."""

from behave import step

import receivers


@step("these bytes arrive at the serial port every {period:d} ms")
def bytes_arrive(context, period):
    data = bytes.fromhex(context.text)
    context.log(f"Bytes: {len(data)}")
    context.stream.start(data, period)


@step("no more bytes arrive at the serial port")
def no_bytes_arrive(context):
    context.stream.stop()


def send_channels(context, encode, first, a, second, b, period):
    assert first != second, "Expected two channels"
    data = encode(receivers.raw_channels({first: a, second: b}))
    context.log(f"Channel {first}: {a:g}, channel {second}: {b:g}, other analog channels: 0", f"Bytes: {data.hex(' ')}")
    context.stream.start(data, period)


@step("the CRSF receiver sends channel {first:d} at {a:g} and channel {second:d} at {b:g} every {period:d} ms")
def crsf_sends(context, first, a, second, b, period):
    send_channels(context, receivers.crsf_channels, first, a, second, b, period)


@step("the FPort receiver sends channel {first:d} at {a:g} and channel {second:d} at {b:g} every {period:d} ms")
def fport_sends(context, first, a, second, b, period):
    context.log("Digital channels: false, no failsafe, no lost frame")
    send_channels(context, receivers.fport_channels, first, a, second, b, period)


@step("the FPort receiver reports a failsafe and sends channel {first:d} at {a:g} and channel {second:d} at {b:g} every {period:d} ms")
def fport_reports_failsafe(context, first, a, second, b, period):
    context.log("Digital channels: false, failsafe, no lost frame")
    send_channels(context, lambda raw: receivers.fport_channels(raw, receivers.FPORT_FAILSAFE), first, a, second, b, period)
