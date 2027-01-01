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


@step("these bytes arrive at the serial port every {period:d} ms")
def bytes_arrive(context, period):
    data = bytes.fromhex(context.text)
    context.log(f"Bytes: {len(data)}")
    context.stream.start(data, period)


@step("no more bytes arrive at the serial port")
def no_bytes_arrive(context):
    context.stream.stop()
