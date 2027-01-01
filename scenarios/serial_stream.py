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

"""A device on the serial port of the test build, which sends bytes once, or again and again in real time."""

import array
import fcntl
import os
import tempfile
import termios
import threading
import time

# Seconds of real time in which the port takes the first bytes
LIMIT = 5


class SerialStream:
    """The port opens a named pipe in place of a terminal. In a terminal, bytes arrive some time after the write, and
    until then it looks as if the port had taken them."""

    def __init__(self):
        self.dir = tempfile.TemporaryDirectory()
        self.path = os.path.join(self.dir.name, "port")
        os.mkfifo(self.path)
        # A port that takes nothing must not block the thread
        self.pipe = os.open(self.path, os.O_RDWR | os.O_NONBLOCK)
        self.thread = None

    def waiting(self):
        """Returns the number of bytes that the port has not taken yet."""
        count = array.array("i", [0])
        fcntl.ioctl(self.pipe, termios.FIONREAD, count)
        return count[0]

    def start(self, data, period_ms):
        """Sends `data` now and then in each period, in place of the bytes before."""
        if self.thread is not None:
            self.stop()
        self.ended = threading.Event()
        self.error = None
        self.thread = threading.Thread(target=self.send, args=(data, period_ms / 1000), daemon=True)
        os.write(self.pipe, data)
        self.thread.start()
        self.wait_until_taken(len(data) - 1)

    def send_once(self, data):
        """Sends `data` once, and returns when the port has taken it. In simulated time, a receiver has handled it before
        that time goes on, as its task has a higher priority than `sys sim`."""
        os.write(self.pipe, data)
        self.wait_until_taken(0)

    def wait_until_taken(self, left):
        end = time.monotonic() + LIMIT
        while self.waiting() > left:
            assert time.monotonic() < end, "Port takes no bytes"
            time.sleep(0.001)

    def send(self, data, period):
        while not self.ended.wait(period):
            try:
                os.write(self.pipe, data)
            except OSError as error:
                self.error = error
                return

    def stop(self):
        assert self.thread is not None, "Expected bytes before"
        self.ended.set()
        self.thread.join()
        self.thread = None
        assert self.error is None, f"Port took no more bytes: {self.error}"
        self.wait_until_taken(0)

    def close(self):
        if self.thread is not None:
            self.ended.set()
            self.thread.join()
        os.close(self.pipe)
        self.dir.cleanup()
