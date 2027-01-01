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

"""A board that runs the scenarios with the tag @board. tools/board_run.py starts them, and board/device.py has its ports.

The board has the image <board>-scenarios of the driver tests already, with the netlists of all these scenarios.
"""

import nfcp_check
from board import device as board
from device import RealTime

TESTCASES = "/int/testcases.nfnet"
COMPLETE = 1


class Board(RealTime):
    """The firmware on a board."""

    def __init__(self):
        self.bases = [f"scenarios/base/{board.board()}/boot.nfnet"]
        self.program = f"out/driver-tests/{board.board()}-scenarios"
        self.port = None
        self.text = ""

    def close(self):
        if self.link is not None:
            self.link.close()
        if self.port is not None:
            self.port.close()

    def load(self, netlist):
        """Restarts the board, so that each scenario begins with the values of its netlist, and returns the result of
        the load. The image has the netlist already: another one than in the scenario is an error."""
        self.link = board.restart()
        self.port = nfcp_check.Port(board.log_port(), None)
        size = dict(nfcp_check.walk_int(self.link, "/int")).get(TESTCASES)
        assert size is not None, f"Missing {TESTCASES}, expected image {self.program}"
        found = nfcp_check.read_file(self.link, TESTCASES, size).decode("ascii")
        assert f"\n{netlist}\n" in found, f"Missing test case in {TESTCASES}"
        state = nfcp_check.session_identity(self.link.open_session())["load_state"]
        return "complete" if state == COMPLETE else f"state {state}"

    def log(self):
        """Returns the complete lines of the log since the restart, without time and task."""
        while data := self.port.read(0.01):
            self.text += data.decode("ascii", "replace")
        return [line.rstrip("\r").split(": ", 1)[-1] for line in self.text.split("\n")[:-1]]
