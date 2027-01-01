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

"""The device of a test on a board, for the test programs that tools/board_run.py
runs. It sets these variables:

    NODEFLIGHT_BOARD       Name of the board
    NODEFLIGHT_COMMIT      Git commit of the work tree, with `-dirty` for uncommitted changes
    NODEFLIGHT_PORT        Port of NFCP
    NODEFLIGHT_LOG_PORT    Port of the log, if it was given
    NODEFLIGHT_DEBUG_PORT  Serial port of the debugger, if it was given
"""

import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import nfcp_check  # noqa: E402

HAS_COMMIT, IS_DIRTY = 1, 2
# Seconds until the log of a board that restarts is there
RETURN = 20


def board():
    return os.environ["NODEFLIGHT_BOARD"]


def log_port():
    """Returns the port of the log. Without one, the case is skipped."""
    return _optional("NODEFLIGHT_LOG_PORT", "log port")


def debug_port():
    """Returns the serial port of the debugger. Without one, the case is skipped."""
    return _optional("NODEFLIGHT_DEBUG_PORT", "debug port")


def _optional(name, text):
    if name not in os.environ:
        raise unittest.SkipTest(f"Missing {text}")
    return os.environ[name]


def commit_text(identity):
    """Returns the commit of a firmware in the form of NODEFLIGHT_COMMIT."""
    text = identity["commit"].hex() if identity["flags"] & HAS_COMMIT else "unknown"
    return text + ("-dirty" if identity["flags"] & IS_DIRTY else "")


def connect():
    """Returns an nfcp_check.Link with an open session. Firmware of another commit is an error, as
    the result of the test would be for that one."""
    link = nfcp_check.Link(os.environ["NODEFLIGHT_PORT"])
    try:
        identity = nfcp_check.session_identity(link.open_session())
        found = commit_text(identity)
        expected = os.environ["NODEFLIGHT_COMMIT"]
        if found != expected:
            raise nfcp_check.CheckError(f"Commit {found} on device, expected {expected}")
    except BaseException:
        link.close()
        raise
    return link


def restart():
    """Restarts the board over NFCP, and returns a link as connect() once the load has ended and the log is there."""
    link, _ = nfcp_check.restart(connect())
    log = os.environ.get("NODEFLIGHT_LOG_PORT")
    if log and not nfcp_check.wait_port(log, False, RETURN):
        link.close()
        raise nfcp_check.CheckError(f"Log port missing {RETURN} s after restart")
    return link
