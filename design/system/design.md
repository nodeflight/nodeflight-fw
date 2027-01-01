# System design

The design divides the [requirements on NodeFlight](requirements.md) between its [seven subsystems](../system_management_plan.md#breakdown). The requirements on the subsystems follow: [Platform](../platform/requirements.md), [Fundamentals](../fundamentals/requirements.md), [Common targets](../common_targets/requirements.md), [Management](../management/requirements.md), [Targets](../targets/requirements.md), [Libraries](../libraries/requirements.md) and [Simulation](../simulation/requirements.md).

```kdl {nfreq}
part nodeflight prefix=nffwd
```

The design describes the intended firmware. [Differences from the code](#differences-from-the-code) lists what is different today.

## Execution

### Use cases

```kdl {nfreq}
use-case uc-1 rev=1 {
    title "Build a product"
    actor "Integrator"
    goal "A control system runs on the device, from text files and without a new firmware image."
    serves "nffw-exec-1@1"
    serves "nffw-exec-2@1"
    serves "nffw-exec-3@1"
    serves "nffw-exec-4@1"
    serves "nffw-exec-5@1"
    serves "nffw-exec-6@1"
}
use-case uc-2 rev=1 {
    title "Combine fast and slow functions"
    actor "Integrator"
    goal "A fast control loop keeps its rate beside radio, recording and file transfer."
    serves "nffw-exec-7@1"
    serves "nffw-exec-8@3"
    serves "nffw-exec-9@2"
    serves "nffw-exec-10@1"
    serves "nffw-exec-11@1"
    serves "nffw-exec-13@1"
}
use-case uc-3 rev=1 {
    title "Correct a wrong application"
    actor "Integrator"
    goal "The device stays reachable after a mistake in the application, and gets a corrected file."
    serves "nffw-exec-12@1"
    serves "nffw-exec-14@1"
}
```

### System model

```mermaid
flowchart LR
  file["Text files<br/>in storage"] --> load
  subgraph nf["NodeFlight"]
    direction LR
    load["<b>Platform</b><br/>loader"] -->|"creates"| calc
    drv1["<b>Targets</b><br/>drivers"] --> in["<b>Common targets</b><br/>sensors, receivers"]
    in -->|"links"| calc["<b>Fundamentals</b><br/>calculation"]
    calc -->|"links"| out["<b>Common targets</b><br/>outputs"]
    out --> drv2["<b>Targets</b><br/>drivers"]
  end
  sen["Sensor,<br/>receiver"] --> drv1
  drv2 --> act["Motor, servo,<br/>pin"]
  classDef ext fill:#fdf0e3,stroke:#d09a6a
  classDef mod fill:#eaf1fa,stroke:#7a9cc6
  classDef base fill:#eaf6ec,stroke:#7fb08a
  class file,sen,act ext
  class in,calc,out mod
  class load,drv1,drv2 base
  style nf fill:#ffffff,stroke:#7a9cc6
```

*Path of a sample from left to right. The schedules of the Platform run the blue parts*

### Decisions

```kdl {nfreq}
design des-1 rev=1 {
    title "Application is a netlist"
    text "The loader reads text files that name each peripheral, schedule, node and link. The firmware creates nothing else. The internal storage holds the first file, which can include files on a memory card."
    meets "nffw-exec-3@1"
    meets "nffw-exec-4@1"
    meets "nffw-exec-5@1"
    meets "nffw-exec-6@1"
}
design des-2 rev=1 {
    title "Nodes run in file order"
    text "A schedule runs its nodes one after the other. A node reads its inputs directly from the outputs of other nodes, so a sample passes from input to output in one run."
    meets "nffw-exec-1@1"
}
design des-3 rev=1 {
    title "Nodes without a product"
    text "Fundamentals contains nodes for mathematics, filters, logic and control. A node for a device knows the device, not the product."
    meets "nffw-exec-2@1"
}
design des-4 rev=1 {
    title "One task and one source for each schedule"
    text "Each schedule is a task of the kernel with one source that starts its runs: a timer, a driver, or another schedule. A link between two schedules passes a value and never waits."
    meets "nffw-exec-7@1"
}
design des-5 rev=1 {
    title "Priority follows urgency"
    text "Sensor drivers have the highest priority, then schedules, receivers, host access and storage, and diagnostics. A task with a higher priority interrupts the others at once. The integrator sets the order of the schedules."
    meets "nffw-exec-8@3"
    meets "nffw-exec-9@2"
    open "The permitted time with interrupts or task switches off, and the processor time for each part, are not defined. The longest times measured on an STM32F7 are 8 us with interrupts off and 14 us with task switches off. No test enforces them."
}
design des-6 rev=1 {
    title "Log has a queue"
    text "A node puts a line into a queue and continues. A full queue loses the line, and a task of low priority writes the output."
    meets "nffw-exec-10@1"
}
design des-7 rev=1 {
    title "No work of variable length in a schedule"
    text "A node has no loop whose length depends on the value of a signal, and waits for nothing. The configuration sets each size and count."
    meets "nffw-exec-11@1"
    open "The permitted variation is not defined."
}
design des-18 rev=1 {
    title "Functions for schedules do not wait without a limit"
    text "A function that a node can call in a schedule does not wait without a limit in time for another task, a lock, space in a buffer or an external part. It exchanges data in a way that needs no wait. Where that is impossible, it does what is possible at once and reports the rest."
    meets "nffw-exec-9@2"
    meets "nffw-exec-10@1"
    meets "nffw-exec-11@1"
}
design des-8 rev=2 {
    title "Load in stages"
    text "The loader starts the nodes in the schedules of a stage together, after the last line of the stage. A node or driver with a task of its own starts with its line, and continues when the stage fails. The load runs below the priority of all schedules. The first error ends it, and the stages before it continue."
    meets "nffw-exec-12@1"
}
design des-9 rev=1 {
    title "Memory only during the load"
    text "Only the loader takes memory, and nothing releases it. A stage that has started has all the memory it needs."
    meets "nffw-exec-13@1"
}
design des-26 rev=1 {
    title "Stage names its version"
    text "Each stage names the version of the firmware that it is written for. The loader compares it with the version that runs. The stage is compatible when the major version is the same and the minor version is not higher."
    meets "nffw-exec-14@1"
}
design des-30 rev=2 {
    title "Time that does not repeat"
    text "The model time does not repeat within 24 days. A shorter counter serves only for differences that are much shorter than its range. For each other counter that repeats within 50 years, and for the model time itself, the documentation states what happens then."
    meets "nffw-exec-15@1"
    meets "nffw-exec-16@1"
}
```

The log is a node with a task of its own. It has to run before the end of its stage, or it could not report an error in this stage.

The order of the stages is a decision of the integrator. Host access belongs in the first stage, so that `uc-3` works.

### Breakdown

| Subsystem | Contribution | Decision |
| --------- | ------------ | -------- |
| Platform | Loader, storage, links, schedules, priorities, log queue, memory. Functions for schedules without a wait | `des-1`, `des-2`, `des-4` to `des-6`, `des-8`, `des-9`, `des-18`, `des-26`, `des-30` |
| Targets | Drivers without a wait in a schedule, timers as a source, clock that does not repeat | `des-4`, `des-5`, `des-7`, `des-18`, `des-30` |
| Common targets | Nodes for devices, drivers as a source, memory card, serial output of the log | `des-1`, `des-3`, `des-4`, `des-6` to `des-8` |
| Fundamentals | General nodes with a bounded execution time, division of a schedule | `des-3`, `des-4`, `des-7` |
| Libraries | Functions with a bounded execution time, reading without a lock, age that does not repeat | `des-7`, `des-18`, `des-30` |
| Management | Host access and recording below the schedules | `des-5` |
| Simulation | None in this chapter | |

`des-18` is about waits in a working system. A failure inside the microcontroller, such as an SPI transfer that never ends, needs no timeout: the firmware cannot recover from it, and each timeout would need its own verification.

```kdl {nfreq}
assumption asm-3 rev=1 {
    title "Working microcontroller"
    text "The microcontroller works as its data sheet and errata sheet describe."
    owner "Product"
    derived "nffwd-des-18@1" {
        reason "The drivers wait for the hardware of the microcontroller without a timeout."
    }
}
```

## Safety

NodeFlight provides permits, safe states, stages that do not disturb each other, and monitors. The integrator connects them to the reaction that the product needs.

### Use cases

```kdl {nfreq}
use-case uc-4 rev=1 {
    title "Switch a hazardous output on"
    actor "Operator"
    goal "The output starts only when the operator intends it."
    serves "nffw-safe-1@2"
    serves "nffw-safe-2@1"
    serves "nffw-safe-3@1"
}
use-case uc-5 rev=1 {
    title "Survive a software fault"
    actor "Operator"
    goal "A fault leaves each output in a known state, and the parts without the fault continue."
    serves "nffw-safe-4@3"
    serves "nffw-safe-6@3"
    serves "nffw-safe-7@1"
    serves "nffw-safe-8@1"
}
use-case uc-6 rev=1 {
    title "Evaluate a configuration"
    actor "Integrator"
    goal "The configuration and the documentation show the state of each output after each failure."
    serves "nffw-safe-5@1"
    serves "nffw-mon-1@1"
}
```

### System model

```mermaid
flowchart LR
  f["Fault"] --> q{"Where?"}
  q -->|"in a stage"| s["This stage stops"] --> so["Its outputs<br/>in the safe state"]
  q -->|"in the kernel or a driver,<br/>or a run that never ends"| a["Firmware stops"] --> ao["All outputs<br/>in the safe state"]
  s -.->|"no more heartbeat"| m["Monitor in<br/>another stage"] -.-> p["Permit withdrawn"] -.-> po["Outputs with<br/>this permit stop"]
  classDef bad fill:#fbe3e3,stroke:#c06060
  classDef fw fill:#eaf1fa,stroke:#7a9cc6
  classDef prj fill:#fdf0e3,stroke:#d09a6a
  class f bad
  class q,s,so,a,ao fw
  class m,p,po prj
```

*Reaction to a fault. Solid: always, by the firmware. Dashed: only when the configuration connects it*

### Decisions

```kdl {nfreq}
design des-10 rev=1 {
    title "Permit is a link of its own type"
    text "Only a permit connects to a permit input. It expires after a short time, and its source renews it in each run, so a stopped source also ends it. The output checks it in each run."
    meets "nffw-safe-1@2"
}
design des-11 rev=1 {
    title "Arming gate"
    text "The arming gate issues a permit after two switches in a fixed order. Each end of the permit requires the complete sequence again."
    meets "nffw-safe-2@1"
}
design des-12 rev=1 {
    title "Permit without the gate"
    text "Other permit sources have a class of their own, and write a warning at the start."
    meets "nffw-safe-2@1"
    meets "nffw-safe-3@1"
}
design des-13 rev=2 {
    title "Safe state for each driver"
    text "Each output driver defines its safe state, since it depends on the connected device. The kernel sets it after a fault, from data that no stage can change. A pin keeps its level."
    meets "nffw-safe-4@3"
}
design des-14 rev=1 {
    title "Memory area for each stage"
    text "The tasks of a stage run without privilege. The memory protection of the processor lets them write to the memory of their own stage only, and they reach the kernel and the drivers through checked calls. The kernel stops a stage that violates this."
    meets "nffw-safe-6@3"
    open "Host access, recorder and SD card run with privilege in the first version, so a fault in them stops the firmware."
}
design des-15 rev=1 {
    title "Halt after a fault with privilege"
    text "The kernel and the drivers can write to all memory, so all data is uncertain after a fault in them. The firmware sets all outputs to their safe state and halts."
    meets "nffw-safe-7@1"
}
design des-16 rev=2 {
    title "No restart by itself"
    text "The firmware restarts neither a stage nor the device after a fault, except by the watchdog, since a restart in motion is not a safe state. After a reset by the watchdog, the device starts no stage."
    meets "nffw-safe-8@1"
}
design des-32 rev=1 {
    title "Watchdog ends a run without an end"
    text "The watchdog finds a run that keeps the processor for about 0.5 s, and stops the whole firmware. The STM32 enters the fault halt. The nRF52840 and the RP2350 reset, and no stage starts. No limit applies to each run, since its check would add load to all runs."
    meets "nffw-safe-6@3"
}
design des-17 rev=1 {
    title "Heartbeat and monitor"
    text "A schedule issues a heartbeat in each run. A monitor in another schedule reports when the heartbeat is too old. Both are nodes in the configuration, and no monitor acts unseen."
    meets "nffw-mon-1@1"
    meets "nffw-safe-5@1"
}
```

| Failure | Motor output `dshot` | Servo output | Pin output |
| ------- | -------------------- | ------------ | ---------- |
| Permit missing | Stop command | No permit input | No permit input |
| Schedule stopped | No signal | Last pulse repeats | Last level stays |
| Fault in its stage, or halt | No signal | No signal | Last level stays |

*Safe state of each output driver*

Only the motor output is [hazardous](../system_management_plan.md#safety). A servo in a hazardous place gets its input from a selector that the permit controls, in the same schedule. This covers a missing permit, but not a stop of that schedule.

### Example: motors off after any fault

A quadcopter has to stop its motors after any fault. A fault in a stage without motors does not stop them by itself, so the product needs a monitor for each such stage:

```mermaid
flowchart LR
  subgraph s1["Stage 1: host access"]
    h1["Heartbeat"]
  end
  subgraph s2["Stage 2: navigation"]
    h2["Heartbeat"]
  end
  subgraph s3["Last stage: flight"]
    direction LR
    m["Monitors"] -->|"run criteria"| g["Arming gate"] -->|"permit"| o["Motor outputs"]
  end
  h1 --> m
  h2 --> m
  classDef fw fill:#eaf1fa,stroke:#7a9cc6
  class h1,h2,m,g,o fw
```

*Every other stage is monitored from the stage with the motors*

| Fault in | Path to the motors | Provided by |
| -------- | ------------------ | ----------- |
| Kernel or driver | Firmware halts, no signal to the motors | Firmware |
| Stage with the motor outputs | Outputs in the safe state | Firmware |
| Stage with the arming gate | Permit expires | Firmware |
| Any other stage | Heartbeat ends, monitor, arming gate, permit | **Configuration** |

Four rules follow for such a product:

1. **The arming gate is in the last stage.** Links lead only to earlier stages, so a gate cannot monitor a later one.
2. **The monitors and the gate run in a schedule with a source of its own stage.** A schedule that follows a monitored one stops with it, and its monitor reports nothing.
3. **Each other stage has a heartbeat.** A fault stops all schedules of its stage, so one is enough for this purpose. A schedule that can stop alone, such as after a sensor failure, needs its own.
4. **The monitors have a higher priority than the monitored schedules.** A calculation that never ends blocks everything below it, also a monitor.

NodeFlight cannot fulfil these conditions itself:

```kdl {nfreq}
assumption asm-1 rev=1 {
    title "Monitors for the required reaction"
    text "The configuration connects a monitor for each stage whose fault has to stop an output."
    owner "Product"
    derived "nffwd-des-17@1" {
        reason "Only the faulty stage stops, and the firmware does not know which stages the product needs."
    }
}
assumption asm-2 rev=1 {
    title "Timeout of the motor controller"
    text "The motor controller stops the motor by itself when the signal ends."
    owner "Product"
    derived "nffwd-des-13@2" {
        reason "The safe state of a motor output after a fault is no signal."
    }
}
```

### Breakdown

| Subsystem | Contribution | Decision |
| --------- | ------------ | -------- |
| Platform | Links only between equal types. Memory areas, checked calls, stop of a stage, halt | `des-10`, `des-13` to `des-16`, `des-32` |
| Libraries | Permit and heartbeat that expire and reject damaged memory. No memory shared by stages | `des-10`, `des-14`, `des-17` |
| Fundamentals | Arming gate, other permit sources, heartbeat source, monitor | `des-11`, `des-12`, `des-17` |
| Common targets | Permit input and safe state of each output, stop of the schedule when a sensor fails | `des-10`, `des-11`, `des-13`, `des-17` |
| Targets | Setting of the memory protection, safe state of a pin or timer without a schedule | `des-13` to `des-15` |
| Management | Works in a stage of its own, without effect on the others | `des-14` |
| Simulation | None in this chapter | |

## Monitoring

### Use cases

```kdl {nfreq}
use-case uc-7 rev=1 {
    title "Find a problem in operation"
    actor "Integrator"
    goal "The device shows which schedule has stopped, which faults occurred, and whether its log is complete."
    serves "nffw-mon-1@1"
    serves "nffw-mon-2@1"
    serves "nffw-mon-5@1"
    serves "nffw-mon-7@1"
}
use-case uc-12 rev=1 {
    title "Check a device before its use"
    actor "Integrator"
    goal "The device runs the firmware and the configuration that were tested."
    serves "nffw-mon-3@1"
}
```

### System model

```mermaid
flowchart LR
  n["Nodes, drivers"] -->|"line"| q["Queue"] --> t["Log task"] --> o["Log outputs"]
  n -->|"queue full"| c["Counter of<br/>lost lines"] --> t
  classDef fw fill:#eaf1fa,stroke:#7a9cc6
  class n,q,c,t,o fw
```

*Path of a log line*

```mermaid
flowchart LR
  p["Driver, node"] -->|"adds 1"| c["Counter of<br/>the fault"] --> t["Fault<br/>monitoring"]
  t -->|"line"| l["Log"]
  t -->|"line"| w["Fault report<br/>on a storage"]
  classDef fw fill:#eaf1fa,stroke:#7a9cc6
  class p,c,t,l,w fw
```

*Path of a reported fault. The report of a stopped schedule is part of [Safety](#safety)*

### Decisions

`des-17` covers a stopped schedule.

```kdl {nfreq}
design des-19 rev=1 {
    title "Log task reports lost lines"
    text "The Platform counts the lines that a full queue loses. The log task writes the number to the log behind the lines that it still had."
    meets "nffw-mon-2@1"
}
design des-27 rev=1 {
    title "Identity from the content"
    text "The firmware and the configuration have an identity each, calculated from their content. The build puts the first one into the firmware, and the loader calculates the second one from the lines that it loads. A host reads both and compares them with those of its own files."
    meets "nffw-mon-3@1"
}
design des-31 rev=1 {
    title "Fault monitoring with a task of its own"
    text "A part registers each of its faults with the Platform during the load, and adds 1 to its counter at each occurrence. A task with a lower priority than every schedule compares the counters and writes the lines, to the log and to a storage that a node of Management offers. Nothing else reads the counters."
    meets "nffw-mon-5@1"
    meets "nffw-mon-6@1"
    meets "nffw-mon-7@1"
}
```

### Breakdown

| Subsystem | Contribution | Decision |
| --------- | ------------ | -------- |
| Platform | Counter and report of lost lines, both identities, fault monitoring | `des-19`, `des-27`, `des-31` |
| Management | Transfer of the identities to a host, file with the faults | `des-27`, `des-31` |
| Common targets | Faults of the devices | `des-31` |
| Fundamentals | Heartbeat source, monitor | `des-17` |
| Libraries | Age of a heartbeat, hash | `des-17`, `des-27` |

## Host access

### Use cases

```kdl {nfreq}
use-case uc-8 rev=1 {
    title "Change the application of a device"
    actor "Integrator"
    goal "The device runs a new application, without access to its memory card."
    serves "nffw-host-1@1"
}
use-case uc-11 rev=1 {
    title "Tune a control loop"
    actor "Integrator"
    goal "A changed gain has effect while the control loop runs."
    serves "nffw-host-2@1"
}
use-case uc-13 rev=1 {
    title "Look into a control loop"
    actor "Integrator"
    goal "The values of the loop are visible, live at a host or afterwards from a recording."
    serves "nffw-host-3@1"
    serves "nffw-mon-4@1"
}
use-case uc-14 rev=1 {
    title "Update the firmware"
    actor "Integrator"
    goal "The device runs a new firmware, also when it is built into a product."
    serves "nffw-host-4@2"
}
```

### System model

```mermaid
flowchart LR
  h["Host"] <-->|"USB or<br/>serial port"| n["<b>Management</b><br/>NFCP"] -->|"new file"| s["<b>Platform</b><br/>storage"]
  n -->|"restart"| l["<b>Platform</b><br/>loader"]
  n <-->|"value"| p["<b>Platform</b><br/>parameters"]
  s --> l
  classDef ext fill:#fdf0e3,stroke:#d09a6a
  classDef mod fill:#eaf1fa,stroke:#7a9cc6
  classDef base fill:#eaf6ec,stroke:#7fb08a
  class h ext
  class n mod
  class s,l,p base
```

*Path of a new application, and of a parameter*

### Decisions

```kdl {nfreq}
design des-20 rev=1 {
    title "One protocol for all connections"
    text "The NodeFlight Control Protocol (NFCP) needs only a stream of bytes, so it is the same over USB and over a serial port. It finds damaged packets and repeats lost ones."
    meets "nffw-host-1@1"
}
design des-21 rev=1 {
    title "New application by file and restart"
    text "The host writes the files of the application to the storage and restarts the device. The nodes and their connections change only with a restart. Parameters can change while the application runs."
    meets "nffw-host-1@1"
    meets "nffw-host-2@1"
}
design des-28 rev=1 {
    title "Copy in the schedule, transfer below"
    text "Selected values are copied to a buffer after the last node of a run. A task below all schedules sends them to the host, or writes them to a file. A full buffer loses the sample."
    meets "nffw-host-3@1"
    meets "nffw-mon-4@1"
}
design des-29 rev=1 {
    title "Boot loader of the chip"
    text "The firmware starts the boot loader that the manufacturer has put into the chip, and that one writes the new firmware. An interrupted update can therefore be repeated."
    meets "nffw-host-4@2"
}
```

### Breakdown

| Subsystem | Contribution | Decision |
| --------- | ------------ | -------- |
| Management | NFCP, live values, recorder | `des-20`, `des-21`, `des-28`, `des-29` |
| Platform | Storage, loader, restart, parameters. Copy of the values after a run | `des-21`, `des-28` |
| Targets | USB and serial port as a stream of bytes, start of the boot loader | `des-20`, `des-29` |
| Libraries | Checksums and framing | `des-20` |

## Portability

### Use cases

```kdl {nfreq}
use-case uc-9 rev=1 {
    title "Move an application to another board"
    actor "Integrator"
    goal "The control logic stays the same, and only the description of the hardware changes."
    serves "nffw-port-1@1"
}
```

### System model

```mermaid
flowchart LR
  c["Control logic"] -->|"name, such<br/>as motor_1"| b["Description<br/>of the board"] -->|"timer, pin"| d["<b>Targets</b><br/>driver"]
  classDef ext fill:#fdf0e3,stroke:#d09a6a
  classDef base fill:#eaf6ec,stroke:#7fb08a
  class c,b ext
  class d base
```

*Orange: files of the application. The name is the only connection between control logic and board*

### Decisions

```kdl {nfreq}
design des-22 rev=1 {
    title "Hardware in a file of its own"
    text "One file gives a name to each peripheral of the board. The control logic uses the names only."
    meets "nffw-port-1@1"
}
design des-23 rev=1 {
    title "One interface for each type of peripheral"
    text "A node uses a peripheral through an interface that is the same on all chips. Only the Targets access the registers of a chip."
    meets "nffw-port-1@1"
}
```

### Breakdown

| Subsystem | Contribution | Decision |
| --------- | ------------ | -------- |
| Platform | Names of peripherals, definition of the interfaces | `des-22`, `des-23` |
| Targets | Drivers with these interfaces, description of each chip | `des-22`, `des-23` |
| Common targets | Nodes that use only the interfaces | `des-23` |

## Simulation

### Use cases

```kdl {nfreq}
use-case uc-10 rev=1 {
    title "Test an application without its hardware"
    actor "Integrator"
    goal "A fault in the control logic shows on a computer, before a test on the device."
    serves "nffw-sim-1@1"
}
```

### System model

```mermaid
flowchart LR
  i["Recorded or<br/>calculated inputs"] --> si["<b>Simulation</b><br/>input nodes"] --> c["Control logic<br/>as on the device"] --> so["<b>Simulation</b><br/>output nodes"] --> o["Outputs"]
  t["<b>Simulation</b><br/>model time"] --> c
  classDef ext fill:#fdf0e3,stroke:#d09a6a
  classDef mod fill:#eaf1fa,stroke:#7a9cc6
  class i,o ext
  class si,c,so,t mod
```

*The simulation replaces the devices and the clock, not the control logic*

### Decisions

```kdl {nfreq}
design des-24 rev=1 {
    title "Same code on the computer"
    text "The firmware also builds as a program for a computer, with the same loader, schedules and calculation nodes. Nodes of the Simulation take the place of those for devices."
    meets "nffw-sim-1@1"
}
design des-25 rev=1 {
    title "Calculations use the model time"
    text "Each time in a calculation comes from the model time. On a device it follows the clock. In a simulation it advances from run to run, so the speed of the computer has no effect."
    meets "nffw-sim-1@1"
}
assumption asm-4 rev=2 {
    title "Correct compilers"
    text "The compilers and their C libraries translate the shared code correctly, with the options of the build. They read and write an aligned value of at most 4 bytes with one instruction."
    owner "Product"
    derived "nffwd-des-24@1" {
        reason "The tests on a computer count for the devices, whose programs come from another compiler."
    }
    derived "nffwd-des-4@1" {
        reason "A link passes a value between two schedules without a wait, so the reader can interrupt the writer."
    }
}
```

### Breakdown

| Subsystem | Contribution | Decision |
| --------- | ------------ | -------- |
| Simulation | Input and output nodes, order of the runs, pause of a schedule | `des-24`, `des-25` |
| Platform | Model time | `des-25` |
| Fundamentals | Calculation that depends only on inputs and model time | `des-24`, `des-25` |
| Targets | Native target, clock of the model time | `des-24`, `des-25` |

## Differences from the code

| Item | Code today |
| ---- | ---------- |
| `des-13`, `des-14`, `nffwplt-mem-3`, `nffwplt-mem-4`, `nffwplt-flt-1`, `nffwplt-flt-4` | Every fault stops the whole firmware, and a stage can write to all memory. In work: nodeflight-fw#kfgm |
| `nffwplt-load-6` | An error that is found at the end of a stage, such as an unknown link or a schedule without a source, is reported with the reason, but without the file and the line |
| `nffwplt-flt-3` | Except on the RP2350, the kernel checks the stack only at a task switch, after other data can have changed. Planned: nodeflight-fw#p3tp |
| `nffwfun-calc-3` | The time of `sin_f` depends on its input, and that of `print_f` on the text that it writes. The [measured times](../../docs/modules/calculation.md#execution-time) are no proven limit |
| `nffw-host-4`, `nffwmgt-ctl-2`, `nffwtgt-chip-3` | The RP2350 has a boot loader for USB, but the firmware does not start it. The STM32 does. Planned: nodeflight-fw#8hqj |
