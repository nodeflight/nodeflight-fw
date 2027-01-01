# Requirements on Common targets

Common targets contains the nodes for devices: timers and pins, sensors, receivers, motor and servo outputs, the memory card, and the serial output of the log. They work on every chip, since they use its peripherals only through the interfaces of the Platform.

The requirements apply to classes of nodes. The description of each node states what is special for its device.

```kdl {nfreq}
part common-targets in=nodeflight prefix=nffwcom
```

| Chapter | Topics |
| ------- | ------ |
| [All devices](#all-devices) | Dependencies, execution time, missing device, unsuitable settings |
| [Sources of a schedule](#sources-of-a-schedule) | Timer, complete samples |
| [Sensors](#sensors) | Failed samples, restart of the sensor |
| [Receivers](#receivers) | Damaged data, loss of the signal |
| [Outputs](#outputs) | Permit, limits, start, safe state |
| [Memory card](#memory-card) | Damaged data, time limit, change of the card |
| [Log output](#log-output) | Port that fails |

```mermaid
flowchart LR
  tim["Timer"] -->|"starts runs"| cal
  sen["<b>Sensor</b>"] -->|"sample,<br/>starts a run"| cal["Control<br/>schedule"]
  rec["<b>Receiver</b>"] -->|"channels,<br/>signal loss"| cmd["Command<br/>schedule"]
  cmd -->|"permit"| out
  cal -->|"throttle"| out["<b>Motor output</b>"]
  cal --> srv["<b>Servo, pin</b>"]
  classDef fw fill:#eaf1fa,stroke:#7a9cc6
  classDef base fill:#eaf6ec,stroke:#7fb08a
  class tim,sen,rec,out,srv fw
  class cal,cmd base
```

*Blue: nodes of Common targets. A schedule has one source, here either the timer or the sensor*

## All devices

```kdl {nfreq}
removed dev-1
requirement dev-2 rev=1 {
    title "Same node on all chips"
    text "A node for a device shall use a peripheral only through its interface in the Platform."
    allocated "nffwd-des-23@1"
    test "No node includes a file of a chip, directly or through another header." on=computer
}
requirement dev-3 rev=1 {
    title "Short time in the schedule"
    text "The part of a node that runs in a schedule shall have an upper limit of its execution time, also when the device does not answer."
    allocated "nffwd-des-7@1"
    test "Number of instructions in each run of the nodes for pins, servos, motors and a receiver, with no answer, errors and answers of all kinds. The time on a chip is not part of it, nor is that of the drivers." on=computer
}
requirement dev-4 rev=1 {
    title "Missing device does not end the load"
    text "A device that does not answer shall not be an error in the stage, and its node shall use it when it answers later."
    derived "nffwd-des-8@2" {
        reason "A device can get its power later than the chip. The rest of the stage can be needed to find the problem."
    }
    test "A sensor and a card that are missing at the load, and are connected afterwards." on=computer
}
requirement dev-5 rev=2 {
    title "Unsuitable setting is an error"
    text "A rate or a mode that the peripheral or the signal of the device does not permit shall be an error in the stage, except a schedule that is faster than the signal of a motor output."
    derived "nffwd-des-8@2" {
        reason "The integrator then sees it at the start, not as a device without a function."
    }
    test "Each setting just inside and just outside its range." on=computer
}
requirement dev-6 rev=1 {
    title "Motor output in a fast schedule"
    text "In a schedule that is faster than its signal, a motor output shall send a new frame only after the end of the one before, drop the others, and write one line to the log at the start."
    need "if possible, drop the frame to dshot, and continue on. Flight will be safe, just less resolution of the motor updates." from="nodeflight-fw#pf0h"
    test "A schedule slightly faster and one much faster than the frames. The motor follows the newest complete frame." on=computer
}
requirement dev-7 rev=1 {
    title "Reported faults"
    text "A sensor shall report each failed transfer of a sample, each restart after missing samples, and a start that fails. A motor output shall report a schedule that is faster than its signal."
    allocated "nffwd-des-31@1"
    test "Each of these faults, and none without its cause." on=computer
}
```

## Sources of a schedule

A timer, a sensor and a receiver can each start the runs of a schedule.

```kdl {nfreq}
requirement src-1 rev=1 {
    title "Rate of a timer"
    text "A timer shall start its schedule at the configured rate within 0.5 %, and give it the period that it really has."
    allocated "nffwd-des-4@1"
    test "Rates over the range of a timer, also some that it can only approximate." on=board
}
requirement src-2 rev=1 {
    title "Complete sample before the run"
    text "A sensor or a receiver shall write all outputs of a sample before it starts the schedule."
    derived "nffwd-des-4@1" {
        reason "The schedule would otherwise calculate with values of two samples."
    }
    test "The schedule compares all outputs with the sample that started it." on=computer
}
```

## Sensors

A failed sample leads to no run. The product notices it by the [monitor](../fundamentals/requirements.md#heartbeat-and-monitor) of the schedule.

```kdl {nfreq}
requirement sen-1 rev=1 {
    title "No run without a new sample"
    text "When a sample fails, a sensor shall keep its last outputs and not start its schedule."
    derived "nffwd-des-17@1" {
        reason "A run with the old sample would renew the heartbeat, and hide the fault from the monitor."
    }
    test "One failed transfer, and a sequence of them." on=computer
}
requirement sen-2 rev=1 {
    title "Sensor gets its settings again"
    text "When a sensor stops to deliver samples, its node shall set it up again until samples arrive."
    derived "nffwd-des-3@1" {
        reason "A disturbance of the supply can reset the sensor alone. Only its node knows the settings."
    }
    test "A sensor that loses its settings during the operation, and one that stops its samples." on=computer
}
requirement sen-3 rev=1 {
    title "Restart ends a permit"
    text "Before the first run after a new setup of the sensor, its schedule shall have stood still for longer than a permit is valid."
    derived "nffwd-des-11@1" {
        reason "A gate in this schedule then requires its sequence again, so motors do not continue with a sensor that has just started."
    }
    test "Shortest possible restart. A gate in the schedule gives no permit afterwards." on=computer
}
```

After a reset of the sensor, one run can get wrong values before the node notices it. This is a known limit.

## Receivers

A receiver reports the loss of the signal. The product decides what follows.

```kdl {nfreq}
requirement rcv-1 rev=1 {
    title "Damaged data is dropped"
    text "A receiver shall change its outputs only from a frame whose length and checksum are right."
    derived "nffwd-des-3@1" {
        reason "The checksum belongs to the protocol, so no other node can find the damage."
    }
    test "Each single wrong bit of a frame, and a valid frame directly after a damaged one." on=computer
}
requirement rcv-2 rev=1 {
    title "Same range for all protocols"
    text "A receiver shall give each analog channel as a number from -1 to 1 with 0 in the centre, and each digital channel as true or false."
    derived "nffwd-des-3@1" {
        reason "The control logic stays the same with another receiver."
    }
    test "Both ends and the centre of the travel, and values beyond the ends." on=computer
}
requirement rcv-3 rev=1 {
    title "Loss of the signal is reported"
    text "A receiver shall report the loss of the signal from the start until the first channel values, and when none arrive for the time in its description, whatever other data arrives."
    derived "nffwd-des-3@1" {
        reason "Only the node knows the protocol, and the product needs the report to end a permit."
    }
    test "Silence, frames without channels, and damaged frames, each for just below and above the time." on=computer
}
requirement rcv-4 rev=1 {
    title "Runs continue without a signal"
    text "During a loss of the signal, a receiver shall start its schedule at least at the interval in its description."
    derived "nffwd-des-4@1" {
        reason "The nodes that react to the loss can be in this schedule."
    }
    test "Runs of the schedule from the start without a signal, and after a loss." on=computer
}
requirement rcv-5 rev=1 {
    title "Failsafe of the receiver is reported"
    text "A receiver whose protocol marks channel values as those of a failsafe shall report the failsafe together with these values."
    derived "nffwd-des-3@1" {
        reason "The marked values do not come from the pilot, but they arrive in time and with the right checksum. No other node can tell them from real ones."
    }
    test "The same channel values with and without the mark, for each protocol that has one." on=computer
}
```

The channels keep their last values during a loss. CRSF also has a command to disarm at once, which its node gives as an output.

## Outputs

Only the motor output is hazardous, so only it has an input for a permit. A throttle of 0 is the lowest speed, not a stop.

```kdl {nfreq}
requirement out-1 rev=1 {
    title "Stop without a permit"
    text "In each run without a valid permit, a motor output shall send the stop command."
    allocated "nffwd-des-10@1"
    test "No permit, an expired one and a damaged one, with full throttle." on=computer
}
requirement out-2 rev=1 {
    title "No signal without a run"
    text "A motor output shall send one command in each run, and none without a run."
    allocated "nffwd-des-13@2"
    test "Commands of the motor outputs in each of 20 runs, and while the schedule stands still for longer than a permit is valid." on=computer
}
requirement out-3 rev=1 {
    title "Invalid number does not reach the device"
    text "When its input is not a number (NaN), a motor output shall send the stop command, and a servo output shall keep its last pulse."
    derived "nffwd-des-3@1" {
        reason "The calculation passes such a value on, and the output is the last place to stop it. The centre is not harmless for every servo."
    }
    test "NaN in the first run, and between valid values." on=computer
}
requirement out-4 rev=1 {
    title "Input is limited to its range"
    text "An output shall use the nearest end of its range for an input outside it."
    derived "nffwd-des-3@1" {
        reason "The limits belong to the signal of the device."
    }
    test "Values at both ends and beyond them, up to infinity." on=computer
}
requirement out-5 rev=1 {
    title "No movement before the first run"
    text "Before its first run, a motor or servo output shall give no signal, and a pin shall be in its off state."
    derived "nffwd-des-8@2" {
        reason "A stage that fails never runs, and its lines have already set up the outputs."
    }
    test "Outputs on a model of the pin, from the load of their nodes to the first run, and in a stage that fails. Before the load, the level is that of the board." on=computer
}
requirement out-6 rev=1 {
    title "Stop commands at the start"
    text "A motor output shall send only stop commands for the first 3 s of its runs."
    derived "nffwd-des-3@1" {
        reason "A motor controller gets ready only with stop commands, and ignores the throttle until then."
    }
    test "Valid permit and full throttle from the first run on." on=computer
}
requirement out-7 rev=1 {
    title "Safe state of each output"
    text "When the Platform requests the safe state, a motor or servo output shall end its signal after the present pulse or frame at the latest, and a pin shall keep its level."
    allocated "nffwd-des-13@2"
    test "Request of the safe state, with the commands at each output recorded. That the driver ends the signal at the pin is part of the tests on the chips." on=computer
}
requirement out-8 rev=2 {
    title "Answer of a motor controller"
    text "A motor output that reads the speed of the motor shall mark it as valid only in a run with an answer whose code and checksum are right."
    derived "nffwd-des-3@1" {
        reason "The control would otherwise use an old speed as the present one."
    }
    test "Missing and late answers, and answers with a wrong code or checksum." on=computer
}
```

The checksum of a DShot answer has only 4 bits. When a single bit is wrong, about 1 of 170 damaged answers still passes, with a wrong speed that counts as valid.

A servo or pin output repeats its last state when its schedule stops. The [system design](../system/design.md#safety) lists the states of all outputs.

## Memory card

```kdl {nfreq}
requirement card-1 rev=1 {
    title "Card is a storage"
    text "A memory card shall be a storage of the Platform with the name of its node."
    allocated "nffwd-des-1@1"
    test "The first file includes a file on the card." on=computer
}
requirement card-2 rev=1 {
    title "Damaged data is an error"
    text "An access to the card shall end with an error when the checksum of a block is wrong or the card rejects it."
    derived "nffwd-des-1@1" {
        reason "The card holds the application, and a wrong value in it would not be visible."
    }
    test "Wrong checksum in both directions, and a rejected block." on=computer
}
requirement card-3 rev=1 {
    title "Access ends in time"
    text "Each access to the card shall end within a limit, also when the card does not answer or is removed."
    derived "nffwd-des-8@2" {
        reason "The load waits for the card, and host access that waits for it could not correct the device."
    }
    test "A model of a card that is removed, or stays busy, at each byte of the commands of a read and of a write, and at some of the data." on=computer
}
requirement card-4 rev=1 {
    title "Another card is a new storage"
    text "After a change of the card, the node shall not complete an access that began with the former one."
    derived "nffwd-des-1@1" {
        reason "The data belongs to the files of the former card, and would damage those of the new one."
    }
    test "A model of a card that another one replaces at the same bytes, and during writes to a file. The other card stays unchanged." on=computer
}
```

## Log output

```kdl {nfreq}
requirement log-1 rev=1 {
    title "Time and task of a line"
    text "The log output shall write each line with the time and the task of its origin."
    derived "nffwd-des-6@1" {
        reason "The queue delays a line, so its place in the output does not show when it was written."
    }
    test "Lines of two tasks, written later than they were created." on=computer
}
requirement log-2 rev=1 {
    title "Port that fails does not end the load"
    text "A serial port that the log output cannot use shall not be an error in the stage."
    derived "nffwd-des-8@2" {
        reason "The end of the load would take host access away as well, and with it the way to correct the application."
    }
    test "Port that refuses its settings. The nodes behind the log output start." on=computer
}
```

`log-2` is an exception from `dev-5`. The log reports the problem at its other outputs.
