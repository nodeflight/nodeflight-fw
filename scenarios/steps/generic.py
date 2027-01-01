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
    context.log(f"Firmware: {context.device.program}", f"Included by {' and '.join(context.device.bases)}", *numbered(context.text))


def numbered(text):
    return (f"{i:3} {line}" for i, line in enumerate(text.splitlines(), 1))


@given('the file "{path}" has the text')
def second_file(context, path):
    context.device.add_file(path, context.text)
    context.log(path, *numbered(context.text))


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


@when('the device loads the test case with "{new}" in place of "{old}"')
def load_changed(context, new, old):
    """Starts the device again. The next steps have the changed test case."""
    assert context.device.link is not None, "Expected a load of the unchanged test case before"
    found = context.netlist.count(old)
    assert found == 1, f"Expected one place with this text, found {found}"
    context.before = context.device.load_answer(), context.device.identity()
    context.netlist = context.netlist.replace(old, new)
    context.log(*(line for line in numbered(context.netlist) if new in line))
    load(context)


@then("the identity of the configuration has changed")
def identity_changed(context):
    before, after = identities(context)
    assert before != after, "Expected another identity"


@then("the identity of the configuration has not changed")
def identity_same(context):
    before, after = identities(context)
    assert before == after, "Expected the same identity"


def identities(context):
    assert hasattr(context, "before"), "Expected two loads"
    result, before = context.before
    after = context.device.identity()
    context.log(f"Before: {before.hex()[:12]}, {result}", f"After: {after.hex()[:12]}, {context.loaded}")
    assert result == context.loaded == "complete", "Expected two complete loads"
    return before, after


@then("the load is complete")
def load_complete(context):
    assert context.loaded == "complete", "Expected complete load"


@then('the load stops in line {line:d} of the test case with "{reason}"')
def load_stops(context, line, reason):
    # Before it, the result has "degraded" if an earlier stage runs, as the one of the base file does
    expected = f"degraded, stop /int/testcase.nfnet:{line}: {reason}"
    assert context.loaded == expected, f"Expected {expected}"


@step('"{output}" is recorded in each run of "{schedule}"')
def record_one(context, output, schedule):
    context.device.record(schedule, [output])


@step('"{first}" and "{second}" are recorded in each run of "{schedule}"')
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


@then('the schedule "{schedule}" has not run')
def has_not_run(context, schedule):
    lines = [line.split() for line in context.netlist.splitlines()]
    assert any(words[:2] == ["sch", schedule] for words in lines), "Expected schedule of the test case"
    # Right after the load, no schedule has run
    recording = context.device.recording
    assert recording is not None and recording.runs, "Expected recorded runs of another schedule"
    runs = context.device.runs_of(schedule)
    context.log("Measured: not in the device" if runs is None else f"Measured: {runs} runs")
    assert not runs, "Expected no run"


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
