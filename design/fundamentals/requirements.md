# Requirements on Fundamentals

Fundamentals contains the nodes that calculate: arithmetic, filters and logic, the arming gate, and the monitors of schedules. None of them uses a peripheral.

The requirements apply to classes of nodes. The description of each node states its function and its limits.

```kdl {nfreq}
part fundamentals in=nodeflight prefix=nffwfun
```

| Chapter | Topics |
| ------- | ------ |
| [Calculation](#calculation) | General nodes, execution time, invalid numbers |
| [Arming](#arming) | Sequence, end of a permit, exceptions |
| [Heartbeat and monitor](#heartbeat-and-monitor) | Report of a stopped schedule |
| [Division of a schedule](#division-of-a-schedule) | Slower schedules |

The example shows the classes in one application:

```mermaid
flowchart LR
  subgraph c["Control schedule"]
    direction LR
    cal["<b>Calculation</b>"] ~~~ src["<b>Heartbeat</b><br/>source"]
  end
  subgraph r["Command schedule"]
    direction LR
    mon["<b>Monitor</b>"] -->|"healthy"| gate["<b>Arming gate</b>"]
  end
  src -->|"heartbeat"| mon
  sw["Two switches"] --> gate
  gate -->|"permit"| out["Hazardous output"]
  classDef ext fill:#fdf0e3,stroke:#d09a6a
  classDef fw fill:#eaf1fa,stroke:#7a9cc6
  class sw,out ext
  class cal,src,mon,gate fw
```

*Blue: nodes of Fundamentals. The product decides what the monitor acts on*

## Calculation

An integrator builds the control logic from general nodes. A node does not know the product, so it cannot decide whether a replaced value is harmless.

```kdl {nfreq}
requirement calc-1 rev=2 {
    title "Set of general nodes"
    text "Fundamentals shall contain a node for each function in the table of general nodes."
    allocated "nffwd-des-3@1"
    test "Each function in the table has a node." on=computer
}
requirement calc-2 rev=2 {
    title "No peripheral"
    text "A node of Fundamentals shall use no peripheral."
    allocated "nffwd-des-3@1"
    test "No node has a peripheral as an argument, and none includes a file of a chip." on=computer
}
requirement calc-3 rev=1 {
    title "Upper limit of the execution time"
    text "The execution time of a node shall have an upper limit that its constants and the number of its inputs determine, for all values at its inputs."
    allocated "nffwd-des-7@1"
    test "Number of instructions in each run of each node on the computer, with the ends of the range, values near 0, infinity and values that are not a number. The time on a chip, and its library for a sine, are not part of it." on=computer
}
requirement calc-4 rev=1 {
    title "Same inputs, same outputs"
    text "The outputs of a node shall depend only on its constants, its inputs since the start, the model time and the nominal period of its schedule."
    allocated "nffwd-des-24@1"
    allocated "nffwd-des-25@1"
    test "Two runs of the same recorded inputs, one of them with pauses between the runs in real time." on=simulation
}
requirement calc-5 rev=1 {
    title "Invalid number stays visible"
    text "When a number at an input is not a number (NaN) and the output depends on it, a node without memory shall not give a number."
    derived "nffwd-des-3@1" {
        reason "A general node cannot know which number is harmless for the product, and an output driver detects NaN."
    }
    test "NaN at each input of each such node." on=computer
}
requirement calc-6 rev=1 {
    title "Invalid number leaves no trace"
    text "After an input that is not a number, a node that sums or filters shall continue from its last valid state."
    derived "nffwd-des-3@1" {
        reason "One wrong sample would otherwise stop the control loop until a restart."
    }
    test "One NaN between valid values. The later outputs equal those without this sample, within the change of one run." on=computer
}
requirement calc-7 rev=1 {
    title "Outputs before the first run"
    text "Before its first run, each output of a node shall be 0 or false, or a valid start value where 0 is not valid."
    derived "nffwd-des-4@1" {
        reason "Another schedule can read the output before the first run. False is the value that prevents arming."
    }
    test "Each output after the load, without a run." on=computer
}
requirement calc-8 rev=1 {
    title "Filter fits its schedule"
    text "A filter with a constant that does not suit the period of its schedule shall be an error in the stage."
    derived "nffwd-des-3@1" {
        reason "The range depends on the rate of the schedule, which can change without a look at the filter."
    }
    test "Constants at both ends of the range and beyond them, at two rates." on=computer
}
```

The table lists the general nodes of `calc-1`. A new function joins when a product needs it:

| Group | Functions |
| ----- | --------- |
| Arithmetic | Add, subtract, multiply, divide, negate, sine |
| Limits | Minimum, maximum, clamp, map to another range |
| Logic | Comparison with hysteresis, and, or, not |
| Choice and memory | Select, hold |
| Time | Integral (free, limited, wrapped), derivative, time between runs |
| Filters | Low-pass of first and second order, high-pass, notch, band-pass, each with a fixed or a moving frequency |

A comparison gives false for a value that is not a number. A filter holds its last output in this run, so a fault of a sensor shows at the sensor, not behind the filter.

## Arming

The arming gate gives the permit for hazardous outputs. The product decides which conditions it checks.

```kdl {nfreq}
requirement arm-1 rev=1 {
    title "Sequence of two switches"
    text "The arming gate shall start a permit only when both switches were off, then the first one turned on, and then the second one, each in a run of its own."
    allocated "nffwd-des-11@1"
    test "Each order of changes of the two switches up to a length of four, from each start position." on=computer
}
requirement arm-2 rev=1 {
    title "Condition for the start"
    text "When the start condition is false in the run in which the second switch turns on, the gate shall not start a permit, and shall require the complete sequence again."
    derived "nffwd-des-11@1" {
        reason "Only the gate knows this moment. A condition such as a low throttle matters then, not later."
    }
    test "The condition is false at this moment, and turns true afterwards. No permit starts." on=computer
}
requirement arm-3 rev=1 {
    title "Condition for the operation"
    text "The gate shall end its permit in the first run in which the operation condition is false."
    derived "nffwd-des-17@1" {
        reason "A monitor only reports. The gate is the place where the product connects the report to an output."
    }
    test "The condition turns false for one run." on=computer
}
requirement arm-4 rev=1 {
    title "Each end needs a new sequence"
    text "After each end of its permit, also by a pause of its own schedule, the gate shall require the complete sequence again."
    allocated "nffwd-des-11@1"
    test "End by the switch, by the condition, and by a pause that is longer than the permit is valid." on=computer
}
requirement arm-5 rev=1 {
    title "Other sources are marked"
    text "The description of a node that starts a permit without the sequence shall mark it as dangerous."
    allocated "nffwd-des-12@1"
    test "Each node with a permit as output, except the gate, has the class for dangerous nodes and a warning." on=computer
}
requirement arm-6 rev=1 {
    title "Other sources warn"
    text "A node that starts a permit without the sequence shall write a warning with its name to the log at each load."
    allocated "nffwd-des-12@1"
    test "The log after the load of each such node." on=computer
}
requirement arm-7 rev=1 {
    title "Start inputs have no effect on a permit"
    text "Once a permit has started, the arming gate shall not end it because of the first switch or the start condition."
    derived "nffwd-des-11@1" {
        reason "The start condition is often false in normal operation, such as a low throttle. A gate that still checked it would stop the motors when the throttle goes up."
    }
    test "With a valid permit, the first switch turns off and the start condition turns false, alone and together. The permit stays valid." on=computer
}
```

## Heartbeat and monitor

A heartbeat shows that its schedule is executed. It does not show that a run was complete, or that its values are correct. NodeFlight provides the monitor, and the product connects its report to a reaction.

```kdl {nfreq}
requirement beat-1 rev=1 {
    title "Heartbeat only from a run"
    text "A heartbeat source shall renew its heartbeat only when its schedule runs it."
    allocated "nffwd-des-17@1"
    test "The heartbeat with and without runs of the schedule." on=computer
}
requirement beat-2 rev=1 {
    title "Report of a stopped schedule"
    text "The monitor shall report a schedule as stopped in its first run after the age of the heartbeat exceeds the configured limit."
    allocated "nffwd-des-17@1"
    test "Ages just below and above the limit, and no heartbeat since the start." on=computer
}
requirement beat-3 rev=1 {
    title "Report ends with a new heartbeat"
    text "After a report, the monitor shall report the schedule as running only after a new heartbeat."
    derived "nffwd-des-17@1" {
        reason "The product relies on the report, however long the stop lasts."
    }
    test "A stop up to each point where a counter of the time wraps." on=computer
}
requirement beat-4 rev=1 {
    title "Monitor only reports"
    text "The monitor shall have no effect except its output."
    allocated "nffwd-des-17@1"
    test "The monitor runs alone, with a heartbeat that is young, too old and damaged. Its inputs, the log, the faults and the runs of the other schedules stay the same. The build checks its output and the functions that it calls." on=computer
}
```

A monitor that has stopped itself keeps its last report. The rules in the [system design](../system/design.md#example-motors-off-after-any-fault) say where a product places it.

## Division of a schedule

```kdl {nfreq}
requirement div-1 rev=1 {
    title "Period of a divided schedule"
    text "The node that starts a schedule after each n-th run of another one shall give it n times the nominal period of that one."
    derived "nffwd-des-4@1" {
        reason "Filters and integrators calculate with the nominal period, so a wrong one gives wrong values without an error."
    }
    test "Factors of 1, 4 and a chain of two divisions." on=computer
}
```
