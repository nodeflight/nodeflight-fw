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

"""The log of the scenarios for behave: each step with its result and what it measured.

builddef/lib/reqs/features.py reads it. The name and the result of a scenario are the only lines without an indent.
"""

import re

from behave.formatter.base import Formatter

# What behave adds to the name of each row of a Scenario Outline
ROW = re.compile(r" -- @\d+\.\d+ .*$")


class ReviewLog(Formatter):
    name = "review"

    def __init__(self, stream_opener, config):
        super().__init__(stream_opener, config)
        self.stream = self.open()
        self.current = None
        self.attached = []

    def write(self, indent, text):
        self.stream.writelines(f"{' ' * indent}{line}\n" for line in text.splitlines())

    def finish(self):
        """Writes the result of the scenario, which behave knows only at the start of the next one."""
        if self.current is not None:
            self.write(0, f"Result: {self.current.status.name}")
            self.write(2, self.current.error_message or self.current.skip_reason or "")
        self.current = None

    def scenario(self, scenario):
        self.finish()
        self.current = scenario
        self.write(0, f"Scenario: {ROW.sub('', scenario.name)}")

    def embedding(self, mime_type, data, caption=None):
        self.attached.append(data)

    def result(self, step):
        self.write(2, f"{step.status.name:9} {step.keyword} {step.name}")
        for text in (*self.attached, step.error_message or ""):
            self.write(12, text)
        self.attached = []

    def eof(self):
        self.finish()
        self.stream.flush()
