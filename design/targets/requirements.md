# Requirements on Targets

A target makes the firmware run on one family of chips. It has the start code, the drivers and the description of each chip, and it is the only part that accesses the registers of a chip. The native target runs the firmware on a computer.

The requirements apply to each supported chip, which is a chip with a board that is tested. Other chips are developed against the same requirements, without a report of their verification. A chip can lack a function, such as the frames for motors.

```kdl {nfreq}
part targets in=nodeflight prefix=nffwtgt
```

| Chapter | Topics |
| ------- | ------ |
| [Drivers](#drivers) | Interface, missing functions, waits, interrupts, lost bytes |
| [Faults](#faults) | Memory protection, detection, safe state |
| [Chip](#chip) | Description, clock, boot loader |
| [Native target](#native-target) | Firmware on a computer |

```mermaid
flowchart LR
  n["Nodes"] --> i["<b>Platform</b><br/>interfaces"] --> d["<b>Driver</b>"] --> r["Registers<br/>of the chip"]
  r -->|"interrupt"| d
  d -->|"event"| k["<b>Platform</b><br/>tasks, schedules"]
  classDef ext fill:#fdf0e3,stroke:#d09a6a
  classDef fw fill:#eaf1fa,stroke:#7a9cc6
  classDef base fill:#eaf6ec,stroke:#7fb08a
  class r ext
  class d fw
  class n,i,k base
```

*Blue: the driver of a target. An interrupt never reaches a node directly*

## Drivers

```kdl {nfreq}
requirement drv-1 rev=2 {
    title "Same behaviour on each chip"
    text "On each supported chip, a driver shall behave as the interface in the Platform describes, for each function that the chip has."
    allocated "nffwd-des-23@1"
    test "One test program for each type of peripheral, on a board of each supported chip. Not the answer of an ESC to a burst." on=board
}
requirement drv-2 rev=2 {
    title "Missing function is an error"
    text "When a node needs a function that the chip does not have, its driver shall refuse the setting. For inverted levels of a serial port, it shall set normal levels and write a warning to the log instead."
    derived "nffwd-des-23@1" {
        reason "The interface is the same on all chips, so the integrator does not see the difference in the application. The board can have an external inverter, which the driver cannot detect."
    }
    test "Each such function on a chip without it." on=board
}
requirement drv-3 rev=2 {
    title "Functions for schedules return in time"
    text "A function of a driver that a node can call in a schedule shall end within 100 us, also when the external device does not answer. A transfer on an SPI bus has the time of its clocks in addition. The time that interrupts and tasks of a higher priority take is not part of the limit."
    allocated "nffwd-des-18@1"
    test "Longest time of each function, with the device and without it. Not with the answer of an ESC to a burst." on=board
}
requirement drv-4 rev=2 {
    title "Interrupts are bounded"
    text "An interrupt, and a section with the interrupts off, shall be limited in time with a bounded worst case execution, without a loop. An interrupt shall only read registers, trigger a task and reset the interrupt."
    need "shall be limited in time with a bounded worst case execution." from="nodeflight-fw#n4n7"
    need "the goal is that it should contain basically only read register, trigger task, reset interrupt, close, and it should be enforced by convention rather than actual timing tests." from="nodeflight-fw#n4n7"
    allocated "nffwd-des-5@1"
    inspection "Each interrupt and each section with the interrupts off, by the convention for drivers."
}
requirement drv-5 rev=3 {
    title "No node in an interrupt"
    text "An interrupt shall run no code of a node, and reach a node only by an event to a task or a schedule. The only exception is a function of a node that stops its output in the exception of the processor for a fault."
    derived "nffwd-des-14@1" {
        reason "An interrupt has access to all memory, so a fault of a node there would not stay in its stage."
    }
    test "No file of a target includes a node, and no driver gets a function of a node. A function for a fault only stops an output." on=computer
}
requirement drv-6 rev=1 {
    title "Stream of bytes"
    text "A serial or USB port shall deliver the received bytes in their order, and count those that it loses."
    allocated "nffwd-des-20@1"
    test "Transfer of a known sequence at the full rate, and with a reader that is too slow." on=board
}
requirement drv-7 rev=1 {
    title "Burst of pulses as given"
    text "On a chip whose timers can send bursts, a driver shall send each burst at 300 000 and 600 000 pulses per second with the number, the order and the widths of the pulses that it was given, and leave the line idle after it. No width shall differ by more than 18 % of the time between two pulses, and the mean time between two pulses by no more than 5 %."
    derived "nffwd-des-23@1" {
        reason "These are the two rates of the motor outputs. Each pulse is one bit of a command: its width is 37.5 % or 75 % of that time, so a pulse that is wrong by more than 18 % is close to the middle, and the motor controller can read the other bit."
    }
    test "Bursts from one output to an input of the same chip, with and without the reception of an answer, and one with a wrong pulse that the measurement has to find. Not several outputs at once, and not a motor controller." on=board
}
```

`drv-4` has no number, and no test measures it. The [convention for drivers](../../docs/implementation/extending.md#interrupts) states the rule.

The exception of `drv-2` for inverted levels is also one from `nffwcom-dev-5`.

The 100 us in `drv-3` are less than the 125 us between two samples of a gyro at 8 kHz, the shortest period of a schedule with a driver. One number for all functions is enough: the calls only start the hardware or copy data. Interrupts and tasks of a higher priority belong to `drv-4` and to the load of the application, not to the function.

A driver waits without a timeout for the chip itself, as [assumption `asm-3`](../system/design.md#breakdown) permits.

## Faults

```kdl {nfreq}
requirement flt-1 rev=1 {
    title "Memory protection"
    text "A target shall let a stage write only to the memory that the Platform gives it, and report each other write as a fault before it changes the memory."
    allocated "nffwd-des-14@1"
    test "A write to each border of the memory of a stage, on a chip of each processor core." on=board
}
requirement flt-2 rev=1 {
    title "Each fault reaches the Platform"
    text "A target shall pass each fault that the processor detects to the Platform, also when the stack of the interrupts is full."
    allocated "nffwd-des-15@1"
    test "Each type of fault, in a task and in an interrupt, and a full stack." on=board
}
requirement flt-3 rev=1 {
    title "Safe state without a schedule"
    text "A target shall bring an output to its safe state when the Platform requests it, with the interrupts off and without a wait."
    allocated "nffwd-des-13@2"
    test "Fault in the middle of a pulse, with the signal at the pin recorded." on=board
}
```

## Chip

```kdl {nfreq}
requirement chip-1 rev=1 {
    title "Description matches the chip"
    text "The description of a chip shall contain only pins, functions and memory that the chip has."
    derived "nffwd-des-22@1" {
        reason "A wrong entry gives a peripheral without a signal, and no error."
    }
    inspection "Comparison with the data of the manufacturer."
}
requirement chip-2 rev=2 {
    title "Clock of the model time"
    text "A target shall give a time that does not go back within 24 days, and that continues while interrupts are off."
    allocated "nffwd-des-30@2"
    derived "nffwd-des-25@1" {
        reason "The model time of the Platform follows this clock, and permits expire by it."
    }
    test "Time against an external reference, under the load of all drivers. The test allows a difference of 0.05 %." on=board
}
requirement chip-3 rev=1 {
    title "Start of the boot loader"
    text "A target whose chip has a boot loader for USB shall start it when the Platform requests it."
    allocated "nffwd-des-29@1"
    test "A host writes a new firmware afterwards, and the device starts it." on=board
}
```

## Native target

```kdl {nfreq}
requirement nat-1 rev=1 {
    title "Firmware on a computer"
    text "The native target shall run the loader, the schedules and the nodes for calculation of the firmware without a change of their code."
    allocated "nffwd-des-24@1"
    test "The native program is built from the files of each firmware, except those of the target, the clock and USB, and no such file has a condition for a target." on=computer
}
```

The native target has no memory protection and no interrupts, so `flt-1` to `flt-3`, `drv-4` and `drv-5` do not apply to it.
