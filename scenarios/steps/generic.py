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

"""The steps of the scenarios. Each does what its sentence says, and fails if it had no effect.

Only `ms pass` lets time pass. A check reads what the device had sent until then, and fails without it. What differs
between the targets is in `context.device`, see device.py.
"""

import math

from behave import given, step, then, when


@given("the test case")
def test_case(context):
    context.netlist = context.text
    lines = context.text.splitlines()
    context.log(f"Firmware: {context.device.program}", f"Included by {' and '.join(context.device.bases)}", *(f"{i:3} {line}" for i, line in enumerate(lines, 1)))


@given("the device runs the test case")
def run(context):
    result = context.device.load(context.netlist)
    context.log(f"load: {result}")
    assert result == "complete", "Expected complete load"


@when("the device loads the test case")
def load(context):
    """Takes any result, which a Then checks."""
    context.loaded = context.device.load(context.netlist)
    context.log(f"load: {context.loaded}")


@then("the load is complete")
def load_complete(context):
    assert context.loaded == "complete", "Expected complete load"


@then('the load stops in line {line:d} of the test case with "{reason}"')
def load_stops(context, line, reason):
    # Before it, the result has "degraded" if an earlier stage runs, as the one of the base file does
    expected = f"degraded, stop /int/testcase.nfnet:{line}: {reason}"
    assert context.loaded == expected, f"Expected {expected}"


@given('"{output}" is recorded in each run of "{schedule}"')
def record_one(context, output, schedule):
    context.device.record(schedule, [output])


@given('"{first}" and "{second}" are recorded in each run of "{schedule}"')
def record(context, first, second, schedule):
    context.device.record(schedule, [first, second])


@step("{time:d} ms pass")
def wait(context, time):
    runs, expected = context.device.wait(time)
    context.log(f"Recorded: {runs} runs")
    # An older run would let a check pass
    assert runs >= expected, f"Expected {expected} runs"


@step('the variable "{name}" is set to {value:g}')
def set_variable(context, name, value):
    found = context.device.set(name, value)
    context.log(f"Value in the device: {found:g}")
    assert math.isclose(found, value, rel_tol=1e-6), f"Expected {value:g}"


@step('the variable "{name}" is set to true')
def set_true(context, name):
    set_bool(context, name, True)


@step('the variable "{name}" is set to false')
def set_false(context, name):
    set_bool(context, name, False)


def set_bool(context, name, value):
    found = context.device.set(name, value)
    context.log(f"Value in the device: {str(found).lower()}")
    assert found is value, f"Expected {str(value).lower()}"


@step('the input "{name}" is set to {value:g}')
def set_input(context, name, value):
    context.device.set_input(name, value)
    context.log("Accepted by the device")


@step('the input "{name}" is set to true')
def set_input_true(context, name):
    set_input(context, name, True)


@step('the input "{name}" is set to false')
def set_input_false(context, name):
    set_input(context, name, False)


def last_value(context, output):
    value = context.device.values(output)[-1]
    context.log(f"Measured: {str(value).lower() if isinstance(value, bool) else format(value, '.6g')}")
    return value


def last_number(context, output):
    value = last_value(context, output)
    assert not isinstance(value, bool), "Expected number"
    return value


@then('"{output}" is true')
def is_true(context, output):
    assert last_value(context, output) is True, "Expected true"


@then('"{output}" is false')
def is_false(context, output):
    assert last_value(context, output) is False, "Expected false"


@then('"{output}" is not a number')
def is_nan(context, output):
    assert math.isnan(last_number(context, output)), "Expected NaN"


@then('"{output}" is {expected:g}')
def equals(context, output, expected):
    assert abs(last_number(context, output) - expected) <= 1e-4, f"Expected {expected:g}, within 0.0001"


@then('"{output}" is between {low:g} and {high:g}')
def between(context, output, low, high):
    assert low <= last_number(context, output) <= high, f"Expected {low:g} to {high:g}"


@then('"{output}" changed in each run')
def changed(context, output):
    values = context.device.values(output)
    same = sum(a == b for a, b in zip(values, values[1:]))
    context.log(f"Measured: {len(values)} runs, {same} without a change")
    assert len(values) > 1 and same == 0, "Expected a change in each run"


@then('the log has the line "{line}"')
def has_line(context, line):
    lines = context.device.log_with(line)
    context.log(f"Found: {lines.count(line)} of {len(lines)} lines")
    assert line in lines, "Missing line"


@then('the log has no line with "{text}"')
def has_no_line(context, text):
    lines = context.device.log_at_rest()
    found = [line for line in lines if text in line]
    context.log(f"Found: {len(found)} of {len(lines)} lines", *found)
    assert lines and not found, "Expected a log without this text"


@then('the recording "{path}" has each value of "{output}" from {first:d} to {last:d}')
def has_recorded(context, path, output, first, last):
    """Each of them once, in this order, and no other value."""
    recording = context.device.read_recording(path)
    names = [channel.name for channel in recording.channels]
    assert output in names, f"Missing output, found {' '.join(names)}"
    values = [sample.values[names.index(output)] for sample in recording.samples]
    assert values, "Expected samples"
    context.log(f"Found: {len(values)} samples, {values[0]:g} to {values[-1]:g}")
    expected = range(first, last + 1)
    assert len(values) == len(expected) and all(
        math.isclose(value, number, rel_tol=1e-6) for value, number in zip(values, expected)), "Expected only these values, each once"
