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

"""What behave does around each scenario: a new device, and a log for the steps."""

import os

from device import Native, NativeRealTime
from serial_stream import SerialStream

PROGRAM = "out/native/nodeflight"
# A test build: it has the nodes of src/target/driver_test/ as well
FIXTURE = "out/driver-tests/native/nodeflight"


def new_device(scenario):
    if "NODEFLIGHT_BOARD" in os.environ:
        # Needs the ports of a board
        from board_device import Board
        return Board()
    if "real_time" in scenario.tags:
        device = NativeRealTime(FIXTURE)
    elif "fixture" in scenario.tags or "disk" in scenario.tags:
        device = Native(FIXTURE)
    else:
        device = Native(PROGRAM)
    if "disk" in scenario.tags:
        device.add_disk()
    return device


def before_scenario(context, scenario):
    context.log = lambda *lines: context.attach("text/plain", "\n".join(lines))
    if "NODEFLIGHT_BOARD" in os.environ and "NODEFLIGHT_LOG_PORT" not in os.environ:
        scenario.skip("Missing log port")
        return
    if "real_time" in scenario.tags and not context.config.userdata.getbool("real_time", True):
        scenario.skip("Left out by the argument no_real_time of the build")
        return
    context.device = new_device(scenario)
    context.add_cleanup(context.device.close)
    if isinstance(context.device, Native) and context.device.program == FIXTURE:
        context.stream = SerialStream()
        context.add_cleanup(context.stream.close)
        context.device.environment["host_tty_loop"] = context.stream.path
