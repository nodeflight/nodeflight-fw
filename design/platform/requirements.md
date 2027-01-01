# Requirements on the Platform

The Platform turns the text files of an application into running schedules. It owns what several nodes share: the configuration, the links, the tasks and the memory.

The requirements come from the decisions of the [system design](../system/design.md), or follow from them with a reason. They describe the intended firmware, and the design lists the [differences from the code](../system/design.md#differences-from-the-code).

```kdl {nfreq}
part platform in=nodeflight prefix=nffwplt
```

| Chapter | Topics |
| ------- | ------ |
| [Loader](#loader) | Files, stages, errors |
| [Links](#links) | Connection of nodes, exchange of values |
| [Schedules](#schedules) | Runs, order, priorities |
| [Peripherals](#peripherals) | Names, shared resources, interfaces |
| [Memory](#memory) | Use during the load, separation of the stages |
| [Faults](#faults) | Stop of a stage, halt, safe state |
| [Log and identity](#log-and-identity) | Full queue, firmware and configuration that run |
| [Fault monitoring](#fault-monitoring) | Report of faults that stop nothing |
| [Storage and parameters](#storage-and-parameters) | Internal storage, changes by a host |
| [Model time](#model-time) | Time and period for calculations |

```mermaid
flowchart LR
  file["Files"] --> load["<b>Loader</b>"] -->|"starts, stage<br/>by stage"| s1
  subgraph sch["<b>Schedules</b>"]
    direction LR
    s1["Schedule<br/>node, node"] -->|"<b>link</b>"| s2["Schedule<br/>node, node"]
  end
  src1["Source"] -->|"starts a run"| s1
  src2["Source"] -->|"starts a run"| s2
  classDef ext fill:#fdf0e3,stroke:#d09a6a
  classDef fw fill:#eaf1fa,stroke:#7a9cc6
  class file,src1,src2 ext
  class load,s1,s2 fw
```

*Loader, links and schedules. Blue: Platform and the nodes that it runs*

## Loader

A stage is a part of a file that starts as one unit. An error ends the load, so a wrong application never runs in part of a stage.

```kdl {nfreq}
requirement load-1 rev=1 {
    title "Only what a file names"
    text "The loader shall create a peripheral, a schedule, a node or a link only when a line of a loaded file names it."
    allocated "nffwd-des-1@1"
    test "An empty file creates nothing. Each type of line creates the item that it names, and no other one." on=computer
}
requirement load-2 rev=1 {
    title "Files that are loaded"
    text "The loader shall read one fixed file of the internal storage, and each file that a loaded file names, from any storage."
    allocated "nffwd-des-1@1"
    test "The first file names a file on another disk, which names a third one. All three are loaded." on=computer
}
requirement load-3 rev=1 {
    title "Stage starts after its last line"
    text "The loader shall run the nodes of a stage only after it has accepted all lines of this stage."
    allocated "nffwd-des-8@2"
    test "The source of a schedule sends signals during the load. No node runs before the end of the stage." on=computer
}
requirement load-4 rev=1 {
    title "First error ends the load"
    text "After an error in a stage, the loader shall start neither this stage nor a later one."
    allocated "nffwd-des-8@2"
    test "An error in the first, a middle and the last line of the second of three stages. Only the first stage runs." on=computer
}
requirement load-5 rev=1 {
    title "Load does not delay earlier stages"
    text "The load of a stage, also one with an error, shall not delay the schedules of the stages that have started before."
    allocated "nffwd-des-8@2"
    test "Period and execution time of a fast schedule of the first stage, while the second one loads." on=board
}
requirement load-6 rev=1 {
    title "Error names its place"
    text "The report of an error in a file shall contain the file, the line and the reason."
    derived "nffwd-des-8@2" {
        reason "An error ends the load, and the integrator needs its place to correct the file."
    }
    test "Each kind of error, with the expected file, line and reason." on=computer
}
requirement load-7 rev=1 {
    title "Version of a stage"
    text "A stage that is written for another major version than that of the firmware, or for a higher minor version, shall be an error in the stage."
    allocated "nffwd-des-26@1"
    test "Stages for a lower, the same and a higher number, for each of the two." on=computer
}
```

A lack of memory is an error in a stage as well. The chapter on [memory](#memory) covers it.

## Links

A link lets a node read an output of another node. It has no copy and no queue, so the reader gets the present value.

```kdl {nfreq}
requirement link-1 rev=1 {
    title "Input gets the named output"
    text "An input shall read the output that its line names."
    allocated "nffwd-des-1@1"
    test "Links to an earlier and to a later line of the stage, and to an earlier stage." on=computer
}
requirement link-2 rev=1 {
    title "Equal types only"
    text "A link between an output and an input of different types shall be an error in the stage."
    allocated "nffwd-des-10@1"
    test "Each pair of different types, such as a number to a permit input." on=computer
}
requirement link-3 rev=1 {
    title "Source exists at the start"
    text "A link to an output that is neither in the same stage nor in an earlier one shall be an error in the stage."
    derived "nffwd-des-8@2" {
        reason "A stage runs before the later ones exist."
    }
    test "Links to an unknown node, an unknown output, and a node of a later stage." on=computer
}
requirement link-4 rev=1 {
    title "Reading does not wait"
    text "A node shall read a link without waiting for the schedule that writes the value."
    allocated "nffwd-des-4@1"
    test "A schedule reads an output before the first run of the schedule that writes it, in the middle of a run that it interrupts, and while that run does not go on." on=computer
}
requirement link-5 rev=1 {
    title "Single value is complete"
    text "A single number or truth value that a node reads from another schedule shall be one that the source has written, never a mix of two."
    derived "nffwd-des-4@1" {
        reason "The reader can interrupt the writer, since no link waits."
    }
    test "Each link type of a single value is a whole number, a decimal or a truth value, of at most 4 aligned bytes, at its source and at its reader." on=computer
}
```

Several values, such as the three axes of a vector, can come from two runs when the reader is in another schedule. A permit and a heartbeat detect this themselves, which belongs to the Libraries. For other values this is a known limit, and no requirement covers it.

## Schedules

A schedule is a list of nodes with a source and a priority. It waits for its source, runs all nodes, and waits again.

```kdl {nfreq}
requirement sch-1 rev=1 {
    title "Nodes run in file order"
    text "In each run, a schedule shall run each of its nodes once, in the order of the file."
    allocated "nffwd-des-2@1"
    test "A chain of nodes gives the output for the present sample. In reverse order, it is one run late for each link." on=computer
}
requirement sch-2 rev=1 {
    title "Exactly one source"
    text "A schedule without a source, or with more than one, shall be an error in the stage."
    allocated "nffwd-des-4@1"
    test "A stage with each of the two errors does not start." on=computer
}
requirement sch-3 rev=1 {
    title "Late runs do not add up"
    text "When its source signals several times during a run, a schedule shall run once more, not once for each signal."
    derived "nffwd-des-4@1" {
        reason "A queue of late runs would calculate with old samples and delay the control further."
    }
    test "One, two and ten signals during a run lead to one more run each." on=computer
}
requirement sch-4 rev=1 {
    title "Schedule follows another one"
    text "A schedule that has another schedule as its source shall start after the last node of each n-th run of that schedule."
    derived "nffwd-des-4@1" {
        reason "The following schedule then finds the values of one complete run."
    }
    test "The following schedule has the higher priority. It reads the values of the same run from the first and the last node." on=computer
}
requirement sch-5 rev=1 {
    title "Higher priority interrupts"
    text "A schedule that its source starts shall interrupt each running schedule that has a lower priority in the configuration."
    allocated "nffwd-des-5@1"
    test "One schedule calculates when the source of another one gives its signal, for each pair of priorities. The other one finishes before the calculation goes on only if its priority is higher. The time on a chip is part of the tests of nffw-exec-8." on=computer
}
requirement sch-6 rev=2 {
    title "Order of the other tasks"
    text "The Platform shall give each task a priority in this order, highest first: sensor drivers, schedules, receivers, the task of the watchdog, host access with log and storage, load and diagnostics."
    allocated "nffwd-des-5@1"
    test "The table of all tasks is compared with this order, and a task without a place in it is an error." on=computer
}
requirement sch-7 rev=1 {
    title "Functions for nodes return in time"
    text "A function of the Platform that a node can call in a schedule shall not wait without a limit in time for another task, a lock, space in a buffer or an external part."
    allocated "nffwd-des-18@1"
    test "Each such function is called while another task holds what it needs." on=computer
}
requirement sch-8 rev=1 {
    title "Node in a schedule of its own stage"
    text "A line that puts its node into a schedule of another stage, or makes the node the source of one, shall be an error in the stage."
    derived "nffwd-des-14@1" {
        reason "A schedule runs with the rights of its stage. A node of another stage in it could write to the memory of that stage, and not to its own."
    }
    test "A node in a schedule of an earlier stage, and one as its source. The load ends with an error, and the earlier stage continues." on=computer
}
```

A line can still name a schedule of an earlier stage to follow it, to record it, or to write simulated outputs. The kernel or the firmware does this work, so no code of the later stage runs there with the rights of the earlier one.

## Peripherals

One file describes the hardware of the board, and the control logic uses only the names in it.

```kdl {nfreq}
requirement per-1 rev=1 {
    title "Peripheral has a name"
    text "A node shall get its peripheral by the name that a line of a loaded file gives to it."
    allocated "nffwd-des-22@1"
    test "The same node runs with two files that give its name to different peripherals." on=computer
}
requirement per-2 rev=1 {
    title "No resource is used twice"
    text "A peripheral that needs a pin or another resource of a peripheral in use shall be an error in the stage."
    derived "nffwd-des-22@1" {
        reason "The names hide the pins, so the integrator does not see the conflict in the control logic."
    }
    test "Two peripherals with a common pin, and two nodes with the same peripheral." on=computer
}
requirement per-3 rev=1 {
    title "One interface for each type"
    text "The Platform shall define one interface for each type of peripheral, without a difference between the chips."
    allocated "nffwd-des-23@1"
    test "Each type has one definition, which includes no file of a chip and has no condition for one." on=computer
}
```

## Memory

```mermaid
flowchart LR
  n1["Nodes of<br/>stage 1"] -->|"write"| m1["Memory of<br/>stage 1"]
  n1 -->|"checked call"| k["Kernel, drivers,<br/>and their memory"]
  n2["Nodes of<br/>stage 2"] -->|"checked call"| k
  n2 -.->|"read only"| m1
  n2 -->|"write"| m2["Memory of<br/>stage 2"]
  classDef fw fill:#eaf1fa,stroke:#7a9cc6
  classDef base fill:#eaf6ec,stroke:#7fb08a
  class n1,n2,m1,m2 fw
  class k base
```

*Access of two stages to the memory. Each other write is a fault*

```kdl {nfreq}
requirement mem-1 rev=1 {
    title "Memory only during the load"
    text "The Platform shall give memory to the loader only, and refuse each request after the load."
    allocated "nffwd-des-9@1"
    test "A request during the load succeeds. The same request after the load fails, and the free memory stays the same." on=computer
}
requirement mem-2 rev=1 {
    title "Lack of memory is an error"
    text "A line that needs more memory than is left shall be an error in the stage."
    derived "nffwd-des-9@1" {
        reason "All memory is taken during the load, so a lack shows there and can end the load like any other error."
    }
    test "Each request of a load fails once. The load ends with an error each time." on=computer
}
requirement mem-3 rev=1 {
    title "Stage writes to its own memory"
    text "A write of a stage to memory outside its own shall be a fault of this stage, and leave that memory unchanged."
    allocated "nffwd-des-14@1"
    test "A node writes to another stage, the kernel and a peripheral." on=board
}
requirement mem-4 rev=1 {
    title "Calls are checked"
    text "A call that lets the kernel or a driver write to an address or an object that does not belong to the calling stage shall be a fault of this stage."
    allocated "nffwd-des-14@1"
    test "Each function that takes an address or an object gets one of another stage." on=board
}
```

The simulation of several runs in one program is an exception from `mem-1`: it takes memory after the load to open its recordings. It exists only on a computer.

Host access, the recorder and the SD card have access to all memory in the first version, so `mem-3` and `mem-4` do not cover them. `nffwd-des-14` keeps this as an open point.

## Faults

A fault in a stage stops this stage. A fault in the kernel, a driver or an interrupt stops the firmware, since it could have changed any data. A run that never ends stops the firmware too.

```kdl {nfreq}
requirement flt-1 rev=1 {
    title "Fault stops the whole stage"
    text "After a fault in a stage, the Platform shall stop all schedules and tasks of this stage, and no other one."
    allocated "nffwd-des-14@1"
    test "A fault in one of two schedules of a stage. Both stop, and the other stages keep their times." on=board
}
requirement flt-2 rev=2 {
    title "Run without an end stops the firmware"
    text "When a run of a schedule never ends, the Platform shall stop all schedules and the signals of all motor and servo outputs within 1 s."
    allocated "nffwd-des-32@1"
    test "A node never returns. After 1 s, the pulses of a servo output have ended, and no schedule runs." on=board
}
requirement flt-3 rev=1 {
    title "Stack overflow is a fault"
    text "The use of more stack than a task has shall be a fault, before it changes other data."
    derived "nffwd-des-14@1" {
        reason "The stacks lie inside the memory of the stage, so its protection does not find an overflow into the next data."
    }
    test "A node uses more stack than its task has. The data beside the stack stays unchanged." on=board
}
requirement flt-4 rev=1 {
    title "Outputs reach the safe state"
    text "When a fault stops a stage or the firmware, the Platform shall set the outputs of each stopped stage to the safe state of their driver, whatever the stage has written before."
    allocated "nffwd-des-13@2"
    test "A stage overwrites all of its memory before the fault. Its servo output still ends its pulses." on=board
}
requirement flt-5 rev=1 {
    title "Fault with privilege halts"
    text "After a fault in the kernel, a driver or an interrupt, the Platform shall stop all tasks and interrupts."
    allocated "nffwd-des-15@1"
    test "A fault in each of the three places. No task and no interrupt runs afterwards." on=board
}
requirement flt-6 rev=2 {
    title "No restart by itself"
    text "After a fault, the Platform shall restart neither a stage nor the device, except by the watchdog."
    allocated "nffwd-des-16@2"
    test "The device stays in the same state for one minute after each kind of fault." on=board
}
requirement flt-7 rev=1 {
    title "Stopped after a watchdog reset"
    text "After a reset by the watchdog, the Platform shall start no stage until a power cycle or a reset by the pin."
    allocated "nffwd-des-16@2"
    test "A start with this reset cause loads nothing, and the same configuration starts after another reset." on=computer
    test "After a reset by the watchdog, no stage starts, also after a software reset. After a power cycle and after a reset by the pin, each stage starts." on=board
}
```

The stop of `flt-2` depends on the chip: the STM32 halts as after a fault with privilege. The nRF52840 and the RP2350 reset, and `flt-7` then keeps every stage from starting.

## Log and identity

```kdl {nfreq}
requirement log-1 rev=1 {
    title "Full queue loses the line"
    text "A line from a schedule that finds the queue of the log full shall be lost, and its writer shall continue at once."
    allocated "nffwd-des-6@1"
    test "The output of the log stops, and a node writes more lines than the queue holds. Its schedule keeps its times." on=computer
}
requirement log-2 rev=1 {
    title "Number of lost lines"
    text "The log shall state how many lines are lost, behind the lines that were in the full queue."
    allocated "nffwd-des-19@1"
    test "A known number of lines is lost, also when no line follows them." on=computer
}
requirement id-1 rev=1 {
    title "Identity of firmware and configuration"
    text "The Platform shall provide one identity of the firmware and one of the loaded lines, which change with each change of the program or of a word in these lines."
    allocated "nffwd-des-27@1"
    test "Each changed word, order of lines and added line gives another identity. A comment does not. The identity of the firmware equals the one in its file." on=computer
}
```

## Fault monitoring

A reported fault stops nothing, unlike the [faults](#faults) above.

```kdl {nfreq}
requirement rep-1 rev=1 {
    title "Lines of a reported fault"
    text "A reported fault shall have a line within 0.2 s of a new occurrence, but at most one line in 10 s. The line has the kind of the fault, the part that has it, and the number of times since the line before."
    allocated "nffwd-des-31@1"
    test "Two faults at different times, one of them often. The numbers of the lines add up to those of the faults, also when the counter starts again at 0." on=computer
}
requirement rep-2 rev=1 {
    title "Report from everywhere"
    text "A task or an interrupt shall be able to report a fault without waiting, and no report shall be lost."
    allocated "nffwd-des-31@1"
    test "An interrupt reports the same fault as the task that it interrupts. The number is the sum." on=computer
}
requirement rep-3 rev=1 {
    title "Storage that is not available"
    text "A line that the storage does not take shall not hold back the log. Its occurrences shall be in a later line to the storage."
    derived "nffwd-des-31@1" {
        reason "A card can be missing, full or in use by a host, and the faults of the start occur before it is ready."
    }
    test "The storage refuses lines before the first one and in between." on=computer
}
requirement rep-4 rev=1 {
    title "Lost run is reported"
    text "The Platform shall report a fault of a schedule each time that the schedule loses one or more runs, since they were triggered while a further one was waiting already."
    allocated "nffwd-des-31@1"
    test "One trigger during a run gives no fault. Two and ten give one fault each." on=computer
}
```

## Storage and parameters

```kdl {nfreq}
requirement stor-1 rev=1 {
    title "Internal storage stays unchanged"
    text "The running firmware shall not change the files in the internal storage."
    derived "nffwd-des-21@1" {
        reason "They give the first stage with the host access, which must survive each mistake of a host."
    }
    test "Each request of a host to write, rename or remove a file there is refused." on=computer
}
requirement par-1 rev=1 {
    title "Change acts at the next read"
    text "A node shall get the changed value of a parameter the next time it reads it."
    allocated "nffwd-des-21@1"
    test "The parameter changes between two runs. The second run calculates with the new value." on=computer
}
requirement par-2 rev=1 {
    title "Unsuitable value is refused"
    text "A new value of another type, or outside the range in the file, shall leave the parameter unchanged and return an error."
    derived "nffwd-des-21@1" {
        reason "The change acts on a running control loop, so a mistake of the host must not reach it."
    }
    test "Values at both limits, beyond them, of each other type, and not a number." on=computer
}
```

## Model time

```kdl {nfreq}
requirement time-1 rev=1 {
    title "One time for all calculations"
    text "Each time that the Platform gives to a node for its calculation shall come from the model time."
    allocated "nffwd-des-25@1"
    test "No node uses the clock of the kernel, except in a list of functions that wait or that show a time to the operator." on=computer
}
requirement time-2 rev=1 {
    title "Nominal period of a schedule"
    text "The Platform shall give each node the nominal period of its schedule, before the first run."
    derived "nffwd-des-25@1" {
        reason "A measured period varies on a device, so a filter would give another result than in the simulation."
    }
    test "A schedule with a known rate and an uneven source. The node gets the nominal period." on=computer
}
```
