# NodeFlight configuration

Syntax and rules for the netlists that a device loads. [Configuration and start](system/startup.md) describes the concept, the boot sequence and the split between board and application.

## Configuration files

A file that the device loads is a netlist, with the suffix `.nfnet`.

Each line holds one instruction, with positional arguments:

| Rule | Value |
| ---- | ----- |
| Separator | Spaces |
| Quotes | `"` encloses spaces and is dropped, as in a shell: `key="a b"` gives the word `key=a b`. Without a closing quote, it runs to the end of the line |
| Length of a line | 509 bytes, without the newline |
| Words of a line | 32 |

| Instruction                               | Description                                                                                                                      |
| ----------------------------------------- | -------------------------------------------------------------------------------------------------------------------------------- |
| `begin <name> <major>.<minor>`            | Opens a stage, see [Stages](#stages)                                                                                             |
| `end <name>`                              | Closes the open stage `<name>` and starts it                                                                                     |
| `per <tag> <peripheral> <res>...`         | Defines a template for a peripheral interface: one resource per slot of the peripheral type, in slot order (table below)         |
| `mod <name> <type> <arg>...`              | Loads a module. Arguments in the order of the `arg` nodes of the module description (`<file>.nfmod`). `-` as `<name>` gives an unnamed instance |
| `sch <name> <prio>`                       | Defines a schedule. `<prio>` is 0 to 7, the priority within the schedule band                                                    |
| `var <name> <type> <value> [<min> <max>]` | Defines a parameter, see [Parameters](#parameters)                                                                               |
| `inc <file>`                              | Adds a file to the read queue. A queued file loads after the current one ends, in order. At most 15 files wait in the queue      |
| `# ...`                                   | Comment                                                                                                                          |

- `per`, `mod`, `sch` and `var` lines belong to a stage. `inc` lines, comments and empty lines are outside of stages.
- A line takes exactly the declared arguments. `-` leaves out an optional module argument. A list, the last argument of some modules, takes all remaining words.

This example sends the log to `uart3`:

```
begin boot 0.1
per uart_st uart3 pin_d08 pin_d09 dma_1_3 dma_1_1
mod - stdout uart_st
end boot
```

A `per` line is only a template and occupies nothing. The `mod` line creates the interface. Several `per` lines can therefore name the same resource, and a later line with the same tag replaces the template. A board file can offer defaults in this way, and an application selects or replaces them.

### Stages

[Stages](system/startup.md#stages) describes start and failure. Nothing of a failed stage is undone: its modules stay created and their tasks keep running, its links stay unconnected and its schedules never start.

| Rule | Detail |
| ---- | ------ |
| Name | 1 to 31 bytes of printable ASCII (0x21 to 0x7e), unique within the load |
| Version | Version of nodeflight-fw that the stage is written for. The major equals that of the firmware, the minor is at most that of the firmware. The firmware is version 0.1 (`src/core/version.h`). The syntax may change in any version until the first release |
| File | A stage begins and ends in one file, without an `inc` inside |
| Nesting | Not possible |
| Schedules | A module runs only in a schedule of its own stage. A schedule can follow one of an earlier stage through `sch_decim`, and a `recorder` can sample one. A schedule needs its source by the `end` of its own stage |

A file cut short inside a stage lacks the `end`, so the stage does not start. A file cut between two stages, or before an `inc` line, loads as complete.

```
begin boot 0.1
per uart_st uart3 pin_d08 pin_none dma_1_4 dma_none
mod - stdout uart_st
per sdcard_cs gpio_d02 pin_d02
per sdcard_spi spi3 pin_c10 pin_c12 pin_c11 dma_none dma_none
mod ext sdcard sdcard_spi sdcard_cs
mod - fault_report ext
end boot

inc /ext/nf/main.nfnet
```

The log, the SD card and the fault report of the `boot` stage run also when the configuration on the SD card fails.

### Resource slots

A `per` line names one resource per slot, in the order of this table. An unused slot takes `pin_none` or `dma_none`, where the peripheral allows it.

| Type | STM32 | nRF52840 | RP2350 |
| ---- | ----- | -------- | ------ |
| `uart` | `tx`, `rx`, `dma_tx`, `dma_rx` | `pin_tx`, `pin_rx` | `tx`, `rx` |
| `spi` | `sck`, `mosi`, `miso`, `dma_tx`, `dma_rx` | `sck`, `mosi`, `miso` | `sck`, `mosi`, `miso`, `dma_tx`, `dma_rx` |
| `gpio` | `pin` | `pin` | `pin` |
| `timer` | `pin`, `dma` | None | None |
| `pwm` | None | `pin` | `pin` |
| `usb_vcp` | No slots | No slots | No slots |

The peripherals of each family:

| Type | STM32F7 | STM32F4 | nRF52840 | RP2350 |
| ---- | ------- | ------- | -------- | ------ |
| `uart` | `uart1` to `uart8` | `uart1` to `uart6` | `uart0`, `uart1` | `uart0`, `uart1` |
| `spi` | `spi1` to `spi6` | `spi1` to `spi5` | `spi0` to `spi2` | `spi0`, `spi1` |
| `gpio` | `gpio_a00`, ... | `gpio_a00`, ... | `gpio_0_00` to `gpio_1_15` | `gpio_00` to `gpio_47` |
| `timer`, `pwm` | `tim1_ch1`, ... | `tim1_ch1`, ... | `pwm0_ch0` to `pwm3_ch3` | `pwm0_a` to `pwm11_b` |
| `usb_vcp` | `usb_vcp`, `usb_vcp2` | `usb_vcp`, `usb_vcp2` | `usb_vcp`, `usb_vcp2` | `usb_vcp`, `usb_vcp2` |

- A chip can have fewer peripherals than its family. The RP2350A has `gpio_00` to `gpio_29` and `pwm0_a` to `pwm7_b`.
- The native target has `host_stdio` and `host_socket`, without slots.
- The hardware description of the family lists the resources that each slot accepts (`src/target/**/<family>.nfchip`, see [Hardware descriptions](hardware_descriptions.md)).
- The RP2350 targets build and have not run on hardware.

#### Serial ports

| Property | STM32F7 | STM32F4 | nRF52840 | RP2350 |
| -------- | ------- | ------- | -------- | ------ |
| Inverted levels | Yes | No, external inverter needed | No, external inverter needed | Yes |
| Baud rate | Bus clock divided by 65535 to 16 | Bus clock divided by 65535 to 16 | 1200 to 1000000 | 9375000 divided by 65535 to 1 |
| Transfer | DMA or interrupt | DMA or interrupt | DMA, interrupt with a reader | Interrupt |

- A module that asks for inverted levels on a chip without them, such as `fport`, gets normal levels and a warning in the log: `[uart warning]: No inversion on F4, needs external inverter`.
- On the nRF52840, `uart0` receives and transmits. `uart1` only transmits, with `pin_none` for `pin_rx`.
- `uart0` with a reader takes an interrupt per byte and TIMER3: 15 % of the CPU for a continuous stream at 420000 baud, 2.5 % for `crsf` at 250 Hz.
- The nRF52840 takes the closest divisor of 16 MHz, also for rates that its product specification does not list. 420000 baud runs at 421052, measured on an nRF52840-DK.

A port refuses a rate out of range with `[uart error]: Baud rate <n> out of range`. The module decides what follows, also for other refusals:

| Module | Reaction |
| ------ | -------- |
| `crsf`, `fport` | The load stops with `Cannot configure serial port` |
| `stdout`, `nfcp` | The load continues without this port, so another port keeps the board reachable. The log shows `[stdout error]` or `[nfcp error]`: `Cannot configure serial port`, if it has another port |

#### SPI

| Family | Transfer | Limits |
| ------ | -------- | ------ |
| STM32, RP2350 | DMA with both streams, interrupt with `dma_none` in both | One stream alone stops the load with `Need both dma or none` |
| STM32F4 | As above | The DMA reaches SRAM only. A module that sends a constant from flash needs the interrupt |
| nRF52840 | Own DMA | Clock of 125, 250 or 500 kHz, 1, 2, 4 or 8 MHz: the fastest that the module accepts. `spi3` is not offered, as it can send corrupted data (Nordic errata, 198) |

#### Pins

| Chip | Peripheral | Limit |
| ---- | ---------- | ----- |
| nRF52840 | `gpio` | All pins, `pin_0_00` to `pin_1_15` |
| nRF52840 | `uart`, `pwm` | 27 pins without the limit of 10 kHz in the product specification |
| nRF52840 | `spi` | These 27 pins, and P1.13 to P1.15 for the Arduino header of the nRF52840-DK |
| RP2350, revision A2 | `gpio` | The internal pull-down does not work (erratum RP2350-E9). An external one of 8.2 kOhm or less is needed. The log shows a warning |
| RP2350 | `pwm` | Both channels of a slice share their [rate](modules/timers_pins.md#rates-of-timers) |

An `spi` on P1.13 to P1.15 runs outside of the specification, which limits these pins to 10 kHz. An SD card there read 6000 blocks and stored a file of 1 MB at 8 MHz without an error. Other pins are the better choice where the wiring is free.

### Errors

Loading stops at the first rejected line. The stage of the line does not start; the stages started before keep running, and tasks started by modules loaded before the line, such as the log, USB and the SD card, keep running. The log names file, line and reason, followed by the identity and the load status ([Device identity and load status](identity.md)):

```
[config error]: /int/boot.nfnet:5: Args 3, need 4
reset: power-on
version: 0.1
build: 00873237713c1a90 27393be28749ea84d527971958a15952dc4fb90d
config: 0f3c...
load: stop /int/boot.nfnet:5: Args 3, need 4
```

| Stop | Result | Log |
| ---- | ------ | --- |
| Before the first started stage | Nothing runs | Reset cause and identity lines |
| After a started stage | Degraded run: the started stages continue | `loaded stage: <name>` for each started stage, a warning with the stage that did not start, then the lines of a complete load |
| Outside of a stage, such as a missing file | One of the first two, by its position | The warning says `stop outside a stage` |
| Out of memory | One of the first two, by its position | Size that did not fit, and the memory left. A smaller file can be written over NFCP or USB for the next start |

A degraded run:

```
loaded stage: boot
[config error]: /ext/nav.nfnet:3: Unknown type foo


NodeFlight loaded
WARNING: DEGRADED, stage nav not started
reset: power-on
version: 0.1
build: 00873237713c1a90 27393be28749ea84d527971958a15952dc4fb90d
config: 9a41...
load: degraded, stop /ext/nav.nfnet:3: Unknown type foo
memory usage: ...
```

Other lines before the `[config error]` line can give the cause, such as `[link error]: Dup source rx` before `Cannot init fport`.

**The log shows lines only after a `stdout` module has loaded**, so this module belongs at the start of the first stage. The [native target](install.md#native-target) shows all lines on its standard output.

The tables group the messages by area. A name in front of a meaning is the instruction, module type or peripheral that reports it.

#### Files and stages

| Message | Meaning |
| ------- | ------- |
| `Cannot open, error <n>` | File cannot be opened; `<n>` is a [file error](#file-errors). Reported as line 0 |
| `Cannot read` | Read error in the file |
| `Out of memory: <n> B, left <m> B` | The line needs a block of `<n>` bytes, `<m>` bytes are left |
| `Kernel objects ><n>` | The line needs a lock or queue, and all `<n>` that the firmware can hold are in use |
| `Line >509B` | Line longer than 509 bytes |
| `NUL byte` | The line has a byte 0x00 |
| `Words >32` | Line of more than 32 words |
| `Unknown instr <word>` | First word is not an instruction |
| `Args <n>, need <m>` | `<n>` words after the instruction, `<m>` required |
| `Not in stage` | `per`, `mod`, `sch`, `var` or `end` outside of a stage |
| `Inc in stage` | `inc` inside a stage |
| `Begin in stage` | `begin` inside a stage; stages do not nest |
| `Bad stage name` | `begin`: name not 1 to 31 bytes of printable ASCII (0x21 to 0x7e) |
| `Bad version <v>` | `begin`: version not of the form `<major>.<minor>`, two decimal integers |
| `Version <v>, need <f>` | `begin`: version `<v>` not supported by the firmware of version `<f>` |
| `Dup stage <name>` | `begin`: stage `<name>` begun before in the load |
| `End <name>, open <b>` | `end`: the open stage is `<b>` |
| `No end <name>` | The file ends inside stage `<name>`. Reported at its `begin` line |
| `Bad int <word>` | Not a decimal integer in the range of `int32_t` |
| `Bad float <word>` | Not a decimal number, or beyond the range of `float` |
| `Bad bool <word>` | Neither `true` nor `false` |
| `Inc queue full` | `inc`: 15 files wait in the queue |

#### File errors

The number in an error about a file, of the loader, the [recorder](modules/recorder.md#recording-errors) and the [fault report](modules/recorder.md#fault-report):

| Error | Meaning |
| ----- | ------- |
| 1 | No such file, directory or disk |
| 2 | Exists already |
| 3 | A directory where a file is needed, or the reverse |
| 4 | Disk full |
| 5 | File is open for writing, or disk is busy for more than 1 s |
| 6 | The USB host has the disk |
| 7 | Read-only disk or file |
| 8 | Invalid path |
| 9 | No FAT or exFAT file system on the disk |
| 10 | No card |
| 11 | Card exchanged while the file was open |
| 12 | Failed read or write, or a damaged file system |

#### Peripherals and resources

| Message | Meaning |
| ------- | ------- |
| `Unknown peripheral <p>` | `per`: no peripheral `<p>` on this chip |
| `Bad resource <r>` | `per`: resource `<r>` cannot fill its slot of the peripheral |
| `Unknown per <tag>` | `mod`: no `per` line with tag `<tag>` |
| `Bad type <p>` | `mod`: peripheral `<p>` of the `per` line is of another type than the argument |
| `Peripheral busy <p>` | `mod`: peripheral `<p>` of the `per` line is in use by an earlier module, under any tag |
| `Resource busy <r>` | `mod`: resource `<r>` is claimed by an interface created before |
| `EXTI line <n> busy` | `mod`: STM32: edge interrupt line `<n>` held by pin number `<n>` of another port |
| `Edge inputs >8` | `mod`: nRF52840: 8 other pins hold the edge interrupt channels |
| `Cannot init <name>` | `mod`: initialization of peripheral `<name>` or of module type `<name>` failed |
| `Socket path in use` | `host_socket`: a process listens on the path, or the file is not a socket |
| `Socket path >107B` | `host_socket`: path longer than 107 bytes |
| `Socket error <n>` | `host_socket`: the system refused the socket; `<n>` is `errno` |

#### Schedules, timers and parameters

| Message | Meaning |
| ------- | ------- |
| `Prio <n>, 0<=x<8` | `sch`: priority out of range |
| `Dup sch <name>` | `sch`: schedule `<name>` defined before |
| `Unknown sch <name>` | `mod`: no `sch` line with name `<name>` |
| `Sch <name> of other stage` | `mod`: schedule `<name>` belongs to an earlier stage, and the argument takes only one of the own stage |
| `Sch <name> has source` | `mod`: schedule `<name>` has a period source from a module before |
| `No rate <f> on <timer>` | `sch_timer`, `servo`, `dshot`, `dshot_bidir`: the timer cannot run at `<f>` Hz |
| `Other rate on <timer>` | `sch_timer`, `servo`, `dshot`, `dshot_bidir`: a channel of the timer has another rate |
| `Other mode on tim<n>` | `dshot_bidir`: STM32: a channel of the timer is used by another module; other modules: by `dshot_bidir` |
| `Fault handlers >16` | `servo`: 16 modules with a fault handler defined before |
| `No bursts` | `dshot`, `dshot_bidir`: RP2350: the `pwm` sends no bursts |
| `Every <n>, min 1` | `print_f`: `every` below 1 |
| `Bad var name` | `var`: name not 1 to 64 bytes of printable ASCII (0x21 to 0x7e) |
| `Dup var <name>` | `var`: parameter `<name>` defined before |
| `Vars >65535` | `var`: 65535 parameters defined before |
| `Range <value>` | `var`: `<value>` outside `<min>` to `<max>`, or `<min>` greater than `<max>` |

#### Disks and USB

| Message | Meaning |
| ------- | ------- |
| `Unknown disk <name>` | `mod`: no registered disk `<name>` |
| `Dup disk <name>` | `usb_msc`: disk `<name>` exported before; `sdcard`: a disk named `<name>`, in any case, registered before |
| `Disks >4` | `sdcard`: 4 disks registered before, `int` included |
| `LUNs >2` | `usb_msc`: 2 disks exported before |
| `USB funcs >4` | `usb_vcp`, `usb_msc`: 4 USB functions registered before |
| `USB itfs >n` | `usb_vcp`, `usb_msc`: the functions need more than `n` USB interfaces |
| `USB IN eps >n` | `usb_vcp`, `usb_msc`: the functions need more than `n` IN endpoints |
| `USB OUT eps >n` | `usb_vcp`, `usb_msc`: the functions need more than `n` OUT endpoints |
| `USB desc >256` | `usb_vcp`, `usb_msc`: the functions need more than 256 bytes of descriptors |
| `USB pins busy` | `usb_vcp`, `usb_msc`: a USB pin is claimed by another resource |

#### Module arguments

| Message | Meaning |
| ------- | ------- |
| `Unknown type <type>` | `mod`: no module type `<type>`; `var`: no parameter type `<type>` |
| `Bad <word>, need > 0` | `der_f` and the [filters](filters.md): `cutoff`, `frequency`, `width` or `min` is 0, negative or not finite |
| `Channels <n>, 1<=x<=29` | `monitor`: number of channels out of range |
| `Bad max_age, 0.001<=x<=60` | `heartbeat_monitor`: `max_age` in seconds out of range |
| `Buffer <n>, min <m>` | `monitor`, `recorder`: buffer smaller than 32 samples of all channels, `<m>` bytes |
| `Monitors >255` | `monitor`: 255 monitors defined before |
| `No recorder name` | `recorder`: `-` as instance name |
| `Dup fault_report` | `fault_report`: second one of the configuration |
| `Dup recorder <name>` | `recorder`: recorder `<name>` defined before |
| `Read-only disk <name>` | `recorder`, `fault_report`: disk `<name>` cannot be written, such as `int` |
| `Sch name >64B` | `recorder`: schedule name longer than 64 bytes |
| `Channels <n>, 1<=x<=255` | `recorder`: number of channels out of range |
| `Decimation <n>, min 1` | `recorder`: decimation below 1; `sch_decim`: factor below 1 |
| `Sch <name> follows itself` | `sch_decim`: the source is the schedule `<name>` itself, or follows it through other `sch_decim` lines |
| `Unknown recorder <name>` | `rec_f`, `rec_b`, `rec_i`: no `recorder` line `<name>` before |
| `Recorder <name> started` | `rec_f`, `rec_b`, `rec_i`: the recorder belongs to an earlier stage |
| `Channel name >64B` | `rec_f`, `rec_b`, `rec_i`: link name longer than 64 bytes |
| `Channels ><n>` | `rec_f`, `rec_b`, `rec_i`: the recorder has its `<n>` channels |
| `Dup channel <name>` | `rec_f`, `rec_b`, `rec_i`: the recorder has the channel `<name>` |
| `Freq <n>, 1<=x<=1000000` | `sch_sim`: frequency out of range |
| `Pause <x> <y>, 0<=x<y` | `sch_sim_pause`: start below 0, or end not above the start |
| `Pause <x> <y> overlaps` | `sch_sim_pause`: a pause of the schedule before overlaps |
| `No sch_sim <name>` | `sch_sim_pause`: no `sch_sim` line for schedule `<name>` before |
| `Bad channel name` | `sim_in_f`, `sim_in_b`, `sim_out_f`, `sim_out_b`: name not 1 to 64 bytes of printable ASCII (0x21 to 0x7e) |
| `Dup input <name>` | `sim_in_f`, `sim_in_b`: input `<name>` defined before |
| `Dup record <name>` | `sim_out_f`, `sim_out_b`: recorded value `<name>` defined before |

#### Link errors

| Moment | Checked | Load status |
| ------ | ------- | ----------- |
| `mod` line | Link names and sources | As the `mod` line |
| `end` of the stage | All links of the stage. The log names each failed one | `load: stop link: <reason>`, with the first reason |
| `end` of the stage, after the links | A source for each schedule, frequencies of [filters](filters.md#limits) | `load: stop sch: No period <name>`, `load: stop sch: Cutoff too high, sch <name>` |

The stage does not start. After a started stage, the status reads `load: degraded, stop ...`.

| Message                      | Meaning                                               |
| ---------------------------- | ----------------------------------------------------- |
| `Bad name <name>`            | Link name not of the form `<module>.<output>`         |
| `Dup source <name>`          | Instance name `<name>` registered before              |
| `Unknown <module>.<output>`  | No instance `<module>`, or no output `<output>` of it |
| `Bad type <module>.<output>` | Output type differs from the type of the argument, or the size of a vector |
| `Unknown @<name>`            | No `var` line `<name>` before the `mod` line          |
| `Bad type @<name>`           | Parameter type differs from the type of the argument  |

## Links

A link connects an output to an argument by its name, `<module>.<output>`: the [instance name](#instance-names) and an output of the module type. An instance named `-` has no reachable outputs.

```
sch fast 0
mod rx fport rc fast
mod sum add_f fast rx.ch1 rx.ch2
mod acc int_f fast sum.out
```

| Target of the link | Result |
| ------------------ | ------ |
| Instance of the same stage, before or after the line | Connected at the `end` of the stage |
| Instance of an earlier stage | Connected |
| Instance of a later stage, or unknown | The load stops, such as `[link error]: Unknown rx.chan2` |
| Output of another type | The load stops |

A list, such as the inputs of `add_f`, has room for 28 links on a line.

### Instance names

The `<name>` of a `mod` line is one word. The firmware does not check it. `/` separates levels by convention, such as `ctrl/roll/kp`.

| Character or name | Effect |
| ----------------- | ------ |
| Printable ASCII (0x21 to 0x7e) | Recommended |
| `.` in the name | The outputs are unreachable: a link name splits at its first `.` |
| Leading `@` | A link name reads as a parameter |
| `-` alone | Unnamed instance |

| Text | Longest name shown |
| ---- | ------------------ |
| Host tools | 64 bytes |
| Task name, `md <type> <name>` | 31 characters in total |
| Reason in the load status | 47 characters in total |
| Log line | 80 characters in total |

The firmware compares names whole, up to the limit of the line. The name of an `sdcard` instance is also a volume name, with more limits:

| Limit | Background |
| ----- | ---------- |
| No `/` | NFCP `FILE` ends the volume name there, and `EXPORT` rejects it |
| No `:` or `\` | FatFs reads `:` as a drive number, NFCP `FILE` rejects `\` |
| Unique among the disks, without regard to case, `int` included | A second disk stops the load with `Dup disk <name>` |
| Short | An NFCP `FILE` path holds at most 60 bytes, `/<name>/` included |

## Parameters

A `var` line defines a parameter: a named value that modules read like a link, and that can change at run time.

| Type    | `<value>`, `<min>`, `<max>` | Range                                    |
| ------- | --------------------------- | ---------------------------------------- |
| `float` | Decimal number              | `<min> <max>`, optional, both or neither |
| `int`   | Decimal integer, `int32_t`  | `<min> <max>`, optional, both or neither |
| `bool`  | `true` or `false`           | None                                     |

```
var roll_kp float 0.42 0 2
mod roll_p mul_f fast roll_err.out @roll_kp
```

`@<name>` takes the place of a link name in an argument of the same type.

| Rule | Detail |
| ---- | ------ |
| Name | 1 to 64 bytes of printable ASCII (0x21 to 0x7e) |
| Range | Without `<min> <max>`, the limits of the type |
| Order | The `var` line comes before its first use, in the same or an earlier stage |
| Decimal number | Optional `-`, digits, optional `.`: `-1.25`, `.5` and `3.`, but not `1e3` or `+1`. Also valid for a `mod` line |
| Rounding | To the nearest `float`. Above about 3.4e38, the number is rejected |
| Change | Over NFCP `PARAM`, with a check of type and range ([NFCP specification](nfcp-specification.md), section 7.6) |
| Before the end of the load | NFCP answers `BUSY`. Started stages read the initial values |
| Effect of a change | The next read by a module. A value is one word, written without synchronization with the schedules |

## Module functions

A page for each group of modules holds examples, behaviour and limits, and a chapter for each module. [Modules](module_descriptions.md) lists all of them.

| Function | Page |
| -------- | ---- |
| Motion sensors | [Motion sensors](modules/sensors.md) |
| Arithmetic, limits, logic, selection, hold | [Calculation](modules/calculation.md) |
| <a id="derivatives"></a>Integrators and derivatives | [Integrators](modules/calculation.md#integrators), [Derivatives](modules/calculation.md#derivatives) |
| Filters | [Filters](filters.md) |
| <a id="arming"></a>Arming | [Arming gate](modules/arming.md#arming-gate) |
| <a id="heartbeat-of-a-schedule"></a><a id="monitor-of-a-schedule"></a>Schedule monitoring | [Heartbeat of a schedule](modules/arming.md#heartbeat-of-a-schedule) |
| Radio receivers | [Radio receivers](modules/receivers_outputs.md#radio-receivers) |
| <a id="failsafe-of-the-esc"></a>Motors | [Motors with DShot](modules/receivers_outputs.md#motors-with-dshot), [Failsafe of the ESC](modules/receivers_outputs.md#failsafe-of-the-esc) |
| <a id="servos"></a>Servos | [Servos](modules/receivers_outputs.md#servos) |
| Timers and pins | [Timers and pins](modules/timers_pins.md) |
| <a id="recorders"></a>Recorders | [Recorder](modules/recorder.md) |
| Live values, log, USB | [Host, log and disks](modules/host.md) |
| Simulated inputs and outputs | [Simulation](simulation.md) |

## Schedule timing

The configured rate of a source is nominal. Each schedule measures what it reaches, from the start of its stage, and the log prints it 1 s after start and then every 10 s:

```
....schedule ......runs ..period .....max ....exec .....max
fast                500     2124     2165        0        1
```

| Column   | Meaning                                                                          |
| -------- | -------------------------------------------------------------------------------- |
| `runs`   | Runs since start, saturates at 2^32 - 1, after 6.2 days at 8 kHz                 |
| `period` | Time between the starts of the last two runs, in µs                              |
| `exec`   | Time of the last run in µs: all modules, and the monitors and recorders that sample it |
| `max`    | Maximum of the column before it since start, the first runs included; never reset |

- `-` marks a figure without a value: a period needs two runs, an execution time one.
- Durations are valid below 2^32 µs, about 71 minutes.
- In a [simulation](simulation.md) the periods are in simulated time and the execution times are those of the build machine.

## Faults

The firmware counts what is wrong in every configuration. The first occurrence of a fault has its line in the log within 0.1 s, with an exception of 10 s after [49.7 days](system/time.md#two-clocks). While the fault goes on, one line every 10 s has the number of times since the last one:

```
[fault]: serial.lost usart3 x1
[fault]: serial.lost usart3 x412
```

A fault is information only. It changes no output and no permit. [`fault_report`](modules/recorder.md#fault-report) keeps the faults of each start in a file.

| Fault | Of | Meaning | Counted |
| ----- | -- | ------- | ------- |
| `dshot.rate` | `dshot`, `dshot_bidir` | The schedule is faster than the frames, so some runs send none. The log has a line with the ratio | Once at the start |
| `recorder.lost` | `recorder` | The disk was busy for longer than the [buffer](modules/recorder.md#buffer-size) lasts | Each dropped sample |
| `sch.lost` | Schedule | A trigger came while a run was already waiting: the schedule is [overloaded](system/scheduling.md#preemption) | Each time, also if several runs in a row are lost |
| `sensor.spi` | Motion sensor | A transfer of a sample failed | Each sample |
| `sensor.start` | Motion sensor | The chip does not start, or is another one. The log has a line with the reason | Each change of the reason, not each attempt |
| `sensor.stopped` | Motion sensor | No interrupt for 2 ms: the module starts the chip again | Each restart |
| `serial.lost` | Serial port | The module reads too slowly, or the interrupt comes too late | Each byte of a full buffer. One per overrun, which can lose more bytes |

A USB port loses no bytes: the host waits.

## Best practice

The files follow the [split between board and application](system/startup.md#board-and-application-split). The device loads `/int/boot.nfnet` first.

```mermaid
flowchart LR
  subgraph INT["/int"]
    B["boot.nfnet"]
    D["defaults.nfnet"]
    N["board.nfboard"]
  end
  subgraph EXT["/ext/nf"]
    M["main.nfnet"]
    A["application files"]
  end
  B -->|"inc, last line"| M
  M -->|"inc, first"| D
  M -->|"inc, by criticality"| A
  N -.->|"read by host tools only"| H["GUI"]
  classDef board fill:#fdf0e3,stroke:#d09a6a
  classDef app fill:#eaf1fa,stroke:#7a9cc6
  classDef host fill:#eeeeee,stroke:#555555
  class B,D,N board
  class M,A app
  class H host
```

*`/int` is part of the firmware image, `/ext` is the card. The board files name the application file, and the application chooses whether to use the defaults of the board.*

| File                   | Holds                                                                  | Does not hold                                  |
| ---------------------- | ---------------------------------------------------------------------- | ---------------------------------------------- |
| `/int/boot.nfnet`      | The log, the way to update the device, the card, and `inc` of `main.nfnet` | The application                            |
| `/int/defaults.nfnet`  | `per` lines for hardware on the chip or soldered to the board          | `mod` lines; hardware that the user wires      |
| `/int/board.nfboard`   | [Metadata of the board](board_metadata.md) for host tools              | Anything that the firmware reads               |
| `/ext/nf/main.nfnet`   | `inc` lines                                                            | `per` and `mod` lines                          |
| Other files on the card | The stages of the application, and `per` lines for wired hardware     |                                                |

### `/int/boot.nfnet`

```
begin boot 0.1

per sdcard_cs gpio_a15 pin_a15
per sdcard_spi spi1 pin_a05 pin_a07 pin_a06 dma_none dma_none

mod ext sdcard sdcard_spi sdcard_cs
mod - fault_report ext

end boot

inc /ext/nf/main.nfnet
```

- **Log first.** The log drops lines while no handler is registered: with `stdout` as the first `mod` line, the errors of the lines after it are shown.
- **Update path in a stage of its own.** On a board that is updated over USB, the first stage holds USB with NFCP and the log only. A fault in a later stage or in a file on the card leaves it running, and the next firmware still goes in over USB.

### `/int/defaults.nfnet`

```
begin defaults 0.1

# uart2 full duplex
per uart2_full uart2 pin_d05 pin_d06 dma_1_6 dma_1_5

# uart2 reception only, for a receiver with one wire
per uart2_rx uart2 pin_none pin_d06 dma_none dma_none

end defaults
```

- **No resource is claimed.** A `per` line stores a template under its tag. Several templates can name the same pins, and only the ones that a module uses claim them.
- **The application can redefine a default.** A later `per` line with the same tag replaces the template.

### `/ext/nf/main.nfnet`

```
inc /int/defaults.nfnet
inc /ext/nf/control-loop.nfnet
inc /ext/nf/sensors.nfnet
inc /ext/nf/telemetry.nfnet
```

A stage that fails leaves the stages before it running, so the files are in the order of their criticality.
