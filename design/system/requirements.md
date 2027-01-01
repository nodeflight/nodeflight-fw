# Requirements on NodeFlight

NodeFlight runs control systems that an integrator describes as a diagram of nodes. The requirements state what the firmware does for the integrator and for the person who operates the device, not how it does it.

A `need` is quoted from the maintainer, or from a document that the maintainer approved. A `proposal` was written by the author, and the maintainer approved it. The [format](../format.md) defines the blocks. Each verification is an outline, and no test refers to it yet.

```kdl {nfreq}
part nodeflight prefix=nffw
```

| Chapter | Topics |
| ------- | ------ |
| [Execution](#execution) | Processing of samples, configuration, scheduling, start and stages, operation time |
| [Safety](#safety) | Permits, safe state, reaction to a software fault |
| [Monitoring](#monitoring) | Schedules, log, recording, identity |
| [Host access](#host-access) | Configuration, parameters, live values and firmware from a host |
| [Portability](#portability) | Chips and boards |
| [Simulation](#simulation) | Same result as on the device |

## Execution

NodeFlight is the platform that a control system runs on. The configuration defines the control system: its nodes, their connections, and the schedules that run them.

```mermaid
flowchart LR
  cfg["Configuration<br/>in storage"] -->|"defines"| app
  subgraph app["Application"]
    direction LR
    s1["Schedule<br/>read and filter"] -->|"last value"| s2["Schedule<br/>control"]
  end
  sen["Sensor"] -->|"samples"| s1
  s2 -->|"commands"| act["Actuator"]
  classDef ext fill:#fdf0e3,stroke:#d09a6a
  classDef fw fill:#eaf1fa,stroke:#7a9cc6
  class cfg,sen,act ext
  class s1,s2 fw
```

*Example of an application with two schedules. Blue: run by NodeFlight*

### Processing of samples

```kdl {nfreq}
requirement exec-1 rev=1 {
    title "Samples are processed"
    text "For each sample, NodeFlight shall read the inputs, calculate the nodes of the application, and write the outputs."
    need "Provide an execution platform for processing samples in a control system." from="nodeflight-fw#43sk"
    test "A control loop with a known step response gives the expected output for each sample." on=simulation
}
requirement exec-2 rev=1 {
    title "General nodes suffice"
    text "An integrator shall be able to build the control logic of a product from general nodes, without a node made for this product."
    need "Generic to build arbitrary control systems" from="README.md"
    test "Two products of a different kind, such as a quadcopter and a temperature control, are built from the same nodes." on=simulation
}
```

### Configuration

A product changes its configuration often and its firmware rarely.

```kdl {nfreq}
requirement exec-3 rev=1 {
    title "Nothing without configuration"
    text "NodeFlight shall use a peripheral, run a schedule or write an output only when the configuration names it."
    need "It is driven by its configuration." from="nodeflight-fw#43sk"
    need "No interfaces or modules are created without configuration." from="README.md of 2020-05-18"
    test "With an empty configuration, no schedule runs and each pin keeps its state after reset." on=board
}
requirement exec-4 rev=1 {
    title "Application without a firmware change"
    text "NodeFlight shall run an application that is defined by text files only, without a change of the firmware image."
    need "It is driven by its configuration." from="nodeflight-fw#43sk"
    need "The configuration is stored as text, and is intended to be updated without updating NodeFlight." from="README.md of 2020-05-18"
    test "One firmware image runs two different applications." on=computer
}
requirement exec-5 rev=1 {
    title "Start from the internal storage"
    text "NodeFlight shall start an application from the internal storage alone."
    need "It reads configuration from storage." from="nodeflight-fw#43sk"
    need "No dependency on external peripherals" from="README.md"
    test "A device without a memory card runs an application." on=computer
}
requirement exec-6 rev=1 {
    title "Start from a memory card"
    text "NodeFlight shall load the configuration of the application from a memory card when the configuration in the internal storage names it."
    need "Stored preferably on an SD card, but can vary dependent on board." from="README.md of 2020-05-18"
    test "A new file on the card changes the application at the next start." on=computer
}
```

### Scheduling

A schedule runs a group of nodes at one rate. Sensors, control and communication need different rates, and the fast ones must not depend on the slow ones.

The reference setup is an application in this repository that measures the processor. It has general nodes only and makes its own signals, so it needs no sensor and no output: sine signals, filters and arithmetic at 8 kHz, and integrals, derivatives and arithmetic at 2 kHz.

```kdl {nfreq}
requirement exec-7 rev=1 {
    title "Schedules are asynchronous"
    text "The schedules of an application shall be able to run asynchronously to each other, each from its own source and at its own rate."
    need "Schedules can be asynchronous to each other." from="nodeflight-fw#43sk"
    test "Two schedules have sources without a common rate. One source pauses, and the other schedule keeps its times." on=simulation
}
requirement exec-8 rev=3 {
    title "Rate of a control loop"
    text "On an STM32F7, NodeFlight shall run the reference setup with one schedule at 8 kHz and one at 2 kHz, without a lost run."
    need "Fast enough for quad copters" from="README.md"
    need "8 kHz for the sensor and 2 kHz for control, on the STM32F7" from="nodeflight-fw#43sk"
    test "Measured runs, period and execution time of each schedule in the reference setup: alone, and with live values, a recording, a file transfer and a full log beside it." on=board
}
requirement exec-9 rev=2 {
    title "Lower priority does not block"
    text "A schedule shall not wait for a function of lower priority, however long that function runs."
    need "Task trace should be allowed to hog the CPU even for longer, and it shouldn't affect higher priority tasks." from="nodeflight-fw#e5ba"
    need "To allow lower priority tasks to not block higher priority tasks." from="nodeflight-fw#3gsk"
    test "The period of a fast schedule while a function of lower priority uses the processor without a pause, and during file transfer and recording." on=board
    open "The permitted delay by short sections that no task can interrupt is not defined."
}
requirement exec-10 rev=1 {
    title "Logging does not block"
    text "A schedule shall not wait for the log, also when the log is full."
    need "Schedules must never block due to logging." from="nodeflight-fw#e5ba"
    test "The nodes of a schedule write more lines than the log takes. Each output stays the same as without them, and the call returns while the log is full." on=computer
}
requirement exec-11 rev=1 {
    title "Execution time is bounded"
    text "The execution time of a schedule shall have an upper limit that the configuration determines, not the values of the signals."
    need "It is important that all execution times are deterministic." from="nodeflight-fw#tk77"
    test "Longest execution time of each node over the full range of its inputs." on=board
    open "The permitted variation below the limit is not defined."
}
```

### Start and stages

A stage is a part of the configuration that starts as one unit. A mistake in one stage must leave a way to correct it, such as the host access of an earlier stage.

```kdl {nfreq}
requirement exec-12 rev=1 {
    title "Failed stage keeps earlier ones"
    text "An error in the configuration of a stage, including a lack of memory, shall not stop a stage that has started before."
    need "What I would like to protect against is a later stage halting the CPU due to memory full, so not even USB interaction works." from="nodeflight-fw#g2f7"
    test "The last stage has an error of each kind: an unknown module, a missing argument, an unknown input, a busy peripheral, a busy resource, a schedule of another stage, or too much memory use. The host access and the schedules of the stages before work in each case." on=computer
}
requirement exec-13 rev=1 {
    title "Memory is reserved at the start"
    text "A stage that has started shall not fail from a lack of memory later."
    need "No allocation should happen from modules outside stage load, which would make it safe." from="nodeflight-fw#g2f7"
    test "The memory use after the start stays the same while every module that the computer has, a recording, a reported fault, and every function of the host access are in use." on=computer
}
requirement exec-14 rev=1 {
    title "Incompatible stage does not start"
    text "NodeFlight shall not start a stage that is written for an incompatible version of the firmware."
    proposal "A stage for an incompatible firmware version does not start." from="nodeflight-fw#dk0d"
    test "A stage for an older, the same and a newer version of the firmware." on=simulation
}
```

### Operation time

A flight of an FPV quad takes about 5 minutes, but another system can run much longer.

```kdl {nfreq}
requirement exec-15 rev=1 {
    title "24 days without a restart"
    text "NodeFlight shall meet its requirements for at least 24 days of operation without a restart."
    need "An system maximum on time is 24 days" from="nodeflight-fw#p3vg"
    test "The firmware runs with its clocks set to shortly before each counter repeats that does so within 24 days." on=simulation
}
requirement exec-16 rev=1 {
    title "Later limits are documented"
    text "The documentation shall state each known limitation that appears in less than 50 years of operation without a restart."
    need "Any known limitations that will break at at runtimes less than 50 years should be documented." from="nodeflight-fw#p3vg"
    inspection "Each counter and time in the code, with the time until it repeats or loses precision."
}
```

| Time | Rationale |
| ---- | --------- |
| 24 days | Milliseconds in a signed number of 32 bits overflow after 24.8 days |
| 50 years | Well above the service life of an installed system without a restart. The value can change when a counter runs continuously |

## Safety

NodeFlight does not know what an output moves, so it cannot decide which state is safe for the product. It gives the integrator an output that needs a permit, a known state after a failure, and stages that do not disturb each other.

```mermaid
flowchart LR
  op["Operator"] -->|"sequence"| src["Permit<br/>source"] -->|"permit"| out["Hazardous<br/>output"] --> dev["Device,<br/>such as a motor"]
  f["Failure"] -->|"safe state"| out
  classDef ext fill:#fdf0e3,stroke:#d09a6a
  classDef fw fill:#eaf1fa,stroke:#7a9cc6
  classDef bad fill:#fbe3e3,stroke:#c06060
  class op,dev ext
  class src,out fw
  class f bad
```

*Path to a hazardous output. Blue: NodeFlight*

### Permits

```kdl {nfreq}
requirement safe-1 rev=2 {
    title "Hazardous output needs a permit"
    text "A hazardous output shall be active only while its permit is valid."
    need "All hazardous drivers and outputs should be controlled by a validated permit to run." from="nodeflight-fw#4ezf"
    test "A motor output runs with a permit. It sends the stop command when the permit is revoked, and when nobody renews it." on=computer
}
```

An output for propulsion is hazardous, and has a permit input. Servo and pin outputs have none. The [plan](../system_management_plan.md#safety) defines the term.

```kdl {nfreq}
requirement safe-2 rev=1 {
    title "Permit needs a sequence"
    text "A permit shall start only after a sequence of at least two input changes in a fixed order, except from a source that writes a warning."
    need "All permits to run hazardous drivers must come from a source with multi-step safety mechanism to reduce risk of accidental trigger." from="nodeflight-fw#4ezf"
    test "Each single input change, each wrong order, and inputs that are on at the start give no permit." on=simulation
}
requirement safe-3 rev=1 {
    title "Permit without a sequence warns"
    text "A permit source without this sequence shall write a warning to the log at each start."
    need "There may be an exception in such a requirement that allows with warning." from="nodeflight-fw#4ezf"
    test "The log of a configuration with such a source contains the warning." on=simulation
}
```

The exception serves test beds, and motors without a propeller.

### Safe state

```kdl {nfreq}
requirement safe-4 rev=3 {
    title "Driver has a safe state"
    text "When its schedule has stopped, its permit is missing, or a fault has halted the firmware, an output driver shall enter the safe state that its design defines for this failure."
    need "All drivers should in case of failures enter a predefined safe state." from="nodeflight-fw#4ezf"
    need "Stopped schedule, missing permit, fault halt" from="nodeflight-fw#43sk"
    need "The normal handling of servos would be rudders, which are not safety critical." from="nodeflight-fw#d0m2"
    test "Each output driver, after each of the three failures, with a measurement at the pin." on=board
}
requirement safe-5 rev=1 {
    title "Reaction to a failure is visible"
    text "Each reaction to a failure shall be visible in the configuration or stated in the documentation."
    need "It should be possible to evaluate the system configuration to determine if it is safe. That means, safety monitors should be explicit, and trustworthy." from="nodeflight-fw#kfgm"
    inspection "Each failure in the safety concept is followed from its detection to the outputs."
}
```

The safe state can be the last value, such as for the servo of a rudder. The design of the driver then says so.

### Reaction to a software fault

The place of the fault decides how much of the firmware stops. A run that never ends stops all of it.

```kdl {nfreq}
requirement safe-6 rev=3 {
    title "Fault stays inside its stage"
    text "After a fault in a stage, only this stage shall stop, and the data of the other stages shall stay unchanged. After a run that never ends, the whole firmware shall stop instead, with the motors off."
    need "I'm leaning toward keeping each stage independent." from="nodeflight-fw#kfgm"
    need "Separation is to isolate the stages from each other, not build dependence." from="nodeflight-fw#kfgm"
    proposal "A run without an end stops the firmware, motors off." from="nodeflight-fw#0x3m"
    test "A stage writes outside its memory. The other stages keep their rates and values." on=board
    test "A stage never ends its calculation. No schedule runs afterwards, and the motor outputs have no signal." on=board
}
requirement safe-7 rev=1 {
    title "Fault in the kernel stops all"
    text "After a fault in the kernel or in a driver, the whole firmware shall stop."
    need "The whole firmware stops when the fault is in the kernel or a driver." from="nodeflight-fw#43sk"
    test "A fault is triggered in the kernel, and in another run in a driver. No schedule runs afterwards." on=board
}
requirement safe-8 rev=1 {
    title "Stopped until a restart"
    text "A stage or a firmware that a fault has stopped shall stay stopped until the device restarts."
    need "Both stay stopped until a restart." from="nodeflight-fw#43sk"
    test "After each kind of fault, the stopped part does not run again. After a restart, it runs." on=board
}
```

A stage can still read values of an earlier stage that has stopped. The integrator detects this with a [monitor](#schedules).

A fault in one stage does not end the permits of another one. A product that has to switch its outputs off after any fault monitors each stage, and withdraws the permit when one stops.

## Monitoring

### Schedules

```kdl {nfreq}
requirement mon-1 rev=1 {
    title "Stopped schedule is reported"
    text "NodeFlight shall provide a monitor that reports to one schedule that another schedule has stopped."
    need "Reading from failed stages would not be guarded separately implicitly, but that would then be explicitly. For example, using health monitoring of schedule execution." from="nodeflight-fw#kfgm"
    test "The monitored schedule pauses. The report comes within the configured time." on=simulation
}
```

### Log

```kdl {nfreq}
requirement mon-2 rev=1 {
    title "Lost log lines are reported"
    text "When lines of the log are lost, the log shall state it."
    need "If logging is full, it should just print that messages are lost from within the log task." from="nodeflight-fw#e5ba"
    test "More lines than the log can output are written. The log contains a note about the lost lines." on=simulation
}
```

### Reported faults

A reported fault is an error in every application, such as a failed transfer. An event that an application can expect, such as a lost radio link, is not one. A reported fault stops nothing, unlike a [software fault](#reaction-to-a-software-fault).

```kdl {nfreq}
requirement mon-5 rev=1 {
    title "Faults are reported"
    text "NodeFlight shall report each error that is one in every application in the log, with its place and its number of times."
    need "It is important that every unique fault is logged, but if a runtime fault continuously triggers, it is important that it won't spam the logs." from="nodeflight-fw#pf0h"
    test "Two faults, one of them in each run of a schedule. The log has both with the right numbers, and stays short." on=simulation
}
requirement mon-6 rev=1 {
    title "Report only informs"
    text "A reported fault shall change no output and no permit, and shall not delay the part in which it occurs."
    need "The intention of fault monitoring is never to block execution, but only to inform." from="nodeflight-fw#t52n"
    test "Faults in each run of a control loop. Each output and the permit stay the same as without them, and the call returns while the task of the faults is held." on=computer
}
requirement mon-7 rev=1 {
    title "Report after the operation"
    text "NodeFlight shall be able to keep the reported faults of each start on a storage, without a host."
    need "That's the main reason for it, to be able to after a flight identify what has happened." from="nodeflight-fw#t52n"
    test "A device runs without a connection, a fault occurs, and the power ends 1 s later or more. The file on the card has the fault." on=computer
}
```

### Recording

```kdl {nfreq}
requirement mon-4 rev=1 {
    title "Recording without a host"
    text "NodeFlight shall be able to record selected values of the application to a storage, without a host."
    proposal "The device can record values of the application without a host, such as in flight." from="nodeflight-fw#n7hb"
    test "A device records values of a schedule without a connection, until the power ends. The file on the card has them." on=computer
}
```

### Identity

```kdl {nfreq}
requirement mon-3 rev=1 {
    title "Host identifies what runs"
    text "A host shall be able to find out whether a device runs a given firmware and a given configuration."
    proposal "A host can find out whether a device runs a given firmware and configuration." from="nodeflight-fw#dk0d"
    test "A host compares its files with a device that has the same files, and with devices that have one changed line or another firmware." on=computer
}
```

## Host access

```kdl {nfreq}
requirement host-1 rev=1 {
    title "Host replaces the application"
    text "A host shall be able to replace the configuration of the application over a serial or USB connection."
    need "For practical reasons, it is recommended to have an SD card slot for configuration storage and logging, and a UART for configuration." from="README.md"
    test "A host writes a new file and restarts the device, over a port that receives a few bytes at a time, as a serial one, and over one that receives packets, as USB." on=computer
}
requirement host-2 rev=1 {
    title "Host changes parameters"
    text "A host shall be able to read and change the parameters of the application while the application runs."
    proposal "A host can read and change parameters while the application runs." from="nodeflight-fw#htwm"
    test "A host changes a gain. The output of the control loop follows without a restart, and the host reads the new value." on=simulation
}
requirement host-3 rev=1 {
    title "Host sees live values"
    text "A host shall be able to see selected values of the application while it runs."
    proposal "A host can see values of the application while it runs." from="nodeflight-fw#n7hb"
    test "A host selects outputs of a control loop, and gets in each run the value that a recording of the same run has." on=simulation
}
requirement host-4 rev=2 {
    title "Host updates the firmware"
    text "A host shall be able to replace the firmware over USB, on each supported chip whose boot loader supports it."
    proposal "A host can update the firmware over USB, without a button on the board." from="nodeflight-fw#n7hb"
    test "A host updates a device in its normal operation." on=board
}
```

## Portability

```kdl {nfreq}
requirement port-1 rev=1 {
    title "Application runs on another board"
    text "The control logic of an application shall run without a change on each board that provides the functions it uses."
    need "No hardware dependent interfaces should be placed in layer 3, to enable re-use between different boards." from="README.md of 2020-05-18"
    need "NodeFlight is intended to be supported by multiple Cortex-M based systems, with hardware abstraction to make the system available for microcontrollers from multiple vendors." from="README.md"
    test "Analysis of the source and of the build: each firmware has the same files of the general nodes and the core, no general node depends on a chip or needs a peripheral, and there is firmware for chips of two vendors. The compiler is taken as correct. The last digits of a calculation can differ." on=computer
}
```

## Simulation

```kdl {nfreq}
requirement sim-1 rev=1 {
    title "Simulation matches the device"
    text "For the same inputs, the control logic shall give the same outputs in the simulation as on the device."
    need "An application should give the same result on a computer as on the device, so faults can be found before a test on hardware." from="docs/system/time.md"
    test "Recorded inputs and outputs of a device are compared with a simulation of the same inputs." on=board
}
```

Two differences in the last digits are accepted, as they are most likely smaller than the error of the sensor data:

- A sine and a tangent are approximations, and each C library has its own.
- The STM32F7 joins a multiplication and an addition into one instruction, which rounds once instead of twice. The option `-ffp-contract=off` would prevent it, but costs processor time: about 0.3 points of load, measured on an STM32F746.
