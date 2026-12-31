# Requirements on Simulation

Simulation runs the control logic of an application on a computer. It takes the place of the clock, the sensors and the outputs, and only the native target has it.

```kdl {nfreq}
part simulation in=nodeflight prefix=nffwsim
```

| Chapter | Topics |
| ------- | ------ |
| [Time](#time) | Due times, order, pause, repeatable results |
| [Inputs and outputs](#inputs-and-outputs) | Values between samples, recording |
| [Control and errors](#control-and-errors) | Host, incomplete simulation |

```mermaid
flowchart LR
  f["File or host"] --> i["<b>Inputs</b>"] --> c["Schedules and nodes<br/>of the application"] --> o["<b>Outputs</b>"] --> g["File"]
  t["<b>Simulated time</b>"] -->|"starts<br/>each run"| c
  classDef ext fill:#fdf0e3,stroke:#d09a6a
  classDef fw fill:#eaf1fa,stroke:#7a9cc6
  classDef base fill:#eaf6ec,stroke:#7fb08a
  class f,g ext
  class i,o,t fw
  class c base
```

*Blue: Simulation. A host can also read each value of the application directly*

## Time

```kdl {nfreq}
requirement time-1 rev=1 {
    title "Exact due times"
    text "Run n of a simulated schedule shall be due at n divided by its rate, without drift."
    allocated "nffwd-des-25@1"
    test "Schedules of 1 kHz and 3 kHz meet at each millisecond, also after a long time." on=computer
}
requirement time-2 rev=1 {
    title "Order of simultaneous runs"
    text "Runs that are due at the same time shall follow the priority of their schedules, highest first."
    allocated "nffwd-des-25@1"
    test "Schedules with a common due time, in each order in the configuration." on=computer
}
requirement time-3 rev=1 {
    title "Repeatable result"
    text "The same application with the same inputs shall give identical outputs, independent of the speed of the computer."
    allocated "nffwd-des-25@1"
    test "Two simulations, one of them on a computer under load." on=simulation
}
requirement time-4 rev=1 {
    title "Pause of a schedule"
    text "Simulation shall be able to stop a schedule for a configured time while the model time and the other schedules continue."
    derived "nffwd-des-24@1" {
        reason "Monitors and permits act only when a schedule stops, which a correct application never shows."
    }
    test "A monitor reports the stopped schedule, and its permit expires." on=simulation
}
```

A receiver that is connected to the simulation through a serial port uses the clock of the computer. `time-3` does not apply to such an application.

## Inputs and outputs

```kdl {nfreq}
requirement io-1 rev=1 {
    title "Input holds its value"
    text "An input shall give the last value that was set for a time up to that of the run, and 0 or false before the first one."
    allocated "nffwd-des-24@1"
    test "Values before, at and after the time of a run." on=computer
}
requirement io-2 rev=1 {
    title "Each run is recorded"
    text "A recorded output shall give one sample for each run of its schedule, with the value after the last node."
    allocated "nffwd-des-24@1"
    test "Number, time and values of the samples of a known calculation." on=simulation
}
```

## Control and errors

```kdl {nfreq}
requirement ctl-1 rev=1 {
    title "Host controls the time"
    text "A host shall be able to run the simulation up to a given time, and receive the selected values of each run without a loss."
    derived "nffwd-des-24@1" {
        reason "A model of the controlled device on the host needs the outputs before it can calculate the next inputs."
    }
    test "A host that sets inputs step by step, and one that reads slowly." on=simulation
}
requirement ctl-2 rev=1 {
    title "Incomplete simulation is an error"
    text "A simulation from files shall end with an error when a line of the configuration fails, an input is missing or an output cannot be written."
    derived "nffwd-des-24@1" {
        reason "A test would otherwise pass with a part of the application."
    }
    test "Each of these errors." on=simulation
}
```

A simulation does not show execution times, a run that interrupts another one, or the drivers. These need a test on a board.
