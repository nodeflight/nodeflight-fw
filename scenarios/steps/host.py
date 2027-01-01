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

"""The steps of what a host does over NFCP besides variables and recorded outputs: files, a restart, and requests that
the device refuses."""

import math

from behave import step, then


def check_values(values, first, last):
    error = "Expected only these values, each once"
    expected = range(first, last + 1)
    assert len(values) == len(expected), error
    assert all(math.isclose(value, number, rel_tol=1e-6) for value, number in zip(values, expected)), error


def log_values(context, values):
    context.log(f"Found: {len(values)} samples, {values[0]:g} to {values[-1]:g}" if values else "Found: no sample")


@then('the recording "{path}" has each value of "{output}" from {first:d} to {last:d}')
def has_recorded(context, path, output, first, last):
    """Each of them once, in this order, and no other value."""
    values = context.device.recorded_values(path, output)
    log_values(context, values)
    check_values(values, first, last)


@then('the recording "{path}" starts with each value of "{output}" from {first:d} to {last:d}')
def starts_with(context, path, output, first, last):
    """The same for a file that the recorder still writes, which has more and more values."""
    count = last - first + 1
    values = context.device.retry(lambda: context.device.recorded_values(path, output), lambda found: len(found) >= count)
    log_values(context, values)
    check_values(values[:count], first, last)


@then('the file "{path}" has a line with "{text}"')
def file_has_line(context, path, text):
    """The device can write it later than the run that causes it."""
    lines = context.device.retry(lambda: context.device.read_lines(path), lambda found: any(text in line for line in found))
    context.log(f"Found: {sum(text in line for line in lines)} of {len(lines)} lines", *lines)
    assert any(text in line for line in lines), "Missing line"


@then('the file "{path}" has no line with "{text}"')
def file_has_no_line(context, path, text):
    context.device.log_at_rest()
    lines = context.device.read_lines(path)
    found = [line for line in lines if text in line]
    context.log(f"Found: {len(found)} of {len(lines)} lines", *lines)
    assert lines and not found, "Expected a file without this text"


@step('the file "{path}" is removed')
def remove(context, path):
    context.device.remove(path)
    assert not context.device.has_file(path), "File still there"
    context.log("Removed")


@then('the device refuses to remove the file "{path}"')
def refuses_removal(context, path):
    check_refused(context, lambda: context.device.remove(path), "BUSY")
    assert context.device.has_file(path), "Missing file"


@step("the device restarts")
def restart(context):
    result = context.device.restart()
    context.log(f"load: {result}")
    assert result == "complete", "Expected a complete load"


@then("the device refuses a restart")
def refuses_restart(context):
    result = context.device.request_restart()
    context.log(f"Answer: result {result}")
    assert result == context.device.RESTART_REFUSED, "Expected a refusal"


@then('the device refuses to set the variable "{name}" to {value:g}')
def refuses_variable(context, name, value):
    before = context.device.get(name)
    assert value != before, "Expected another value than the present one"
    check_refused(context, lambda: context.device.set(name, value), "BLOCKED")
    assert context.device.get(name) == before, "Changed value"


def check_refused(context, request, status):
    found = context.device.status_of(request)
    context.log(f"Answer: {found}")
    assert found == status, f"Expected {status}"
