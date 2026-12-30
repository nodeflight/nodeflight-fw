# NodeFlight configuration

All configuration is store in text files on a virtual file system.

## Configuration storage

Configuration is stored in files in a mapped file system. While configuration loads, more file systems may be mounted and gives access to more configuration.

On the internal storage, extra netlists may be provided to load on board sensors for easy use.

For smaller systems, without access to SD card, it is possible to store all configuration in the on-board file system

## Terminology

Some common names are used:

| Name  | Description                                                                                               |
| ----- | --------------------------------------------------------------------------------------------------------- |
| `tag` | Identifies an object. tags can be re-used between different types of storage, even though not recommended |

## Configuration files

No intefaces or modules is created without configuration.

The configuration is stored as text, and is intended to be updated without updating nodeflight. A file that the device loads is a netlist, with the suffix `.nfnet`.

Each line holds one instruction. Words are separated by spaces. A double quote anywhere in a word encloses spaces and is dropped, as in a shell: `key="a b"` gives the word `key=a b`. A quote without its closing quote runs to the end of the line. Arguments are positional. A line holds at most 509 bytes, excluding its newline, and at most 32 words.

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

`per`, `mod`, `sch` and `var` lines belong to a stage; `inc` lines, comments and empty lines are outside of stages.

A line takes exactly the arguments that its instruction, peripheral type or module type declares; too few or too many reject the line. An optional module argument takes `-` to be left out. A list, which is the last argument of some module types, takes all remaining words of the line.

Example:

```
begin boot 0.1
per uart_st uart3 pin_d08 pin_d09 dma_1_3 dma_1_1
mod - stdout uart_st
end boot
```

The example registers a configuration for an _interface_ in the first line, and creates an stdout _module_ using the an _interface_ defined in the previous line, connecting stdout to uart3. (adding debug output functionality)

Note that the `per` line just creates the template for the interface, but doesn't create the interface. This is important for building multiple `per`-lines using the same resource, even though only one of the interfaces is created. It makes it possible to add a template configuration for hardware, followed by application configuration for functionality afterwards, for separation. A later `per` line with the same tag replaces the template.

### Stages

A stage is a part of the configuration that starts as a whole: `begin <name> <major>.<minor>`, its lines, `end <name>`. Each line takes effect at once: a `mod` line creates its module and starts its tasks, such as the log, USB or the SD card. At `end`, the stage starts: the links requested in the stage resolve ([Links](#links)), the schedule clients of its modules initialize, and its schedules start. A schedule runs only the clients of started stages.

The stages start in order. A stage that fails stops the load; the stages started before keep running, and later stages are not loaded. Stages of different criticality follow each other: basic flight first, navigation or maps later. Nothing of a failed stage is undone: its modules stay created and their tasks keep running, its links stay unconnected and its schedules never start.

- `<name>` is 1 to 31 bytes of printable ASCII (0x21 to 0x7e), unique within the load. `end` names the open stage.
- `<major>.<minor>` is the version of nodeflight-fw the stage is written for: two decimal integers. The major equals the major of the firmware, and the minor is at most the minor of the firmware. The firmware is version 0.1 (`src/core/version.h`). Until the first release the syntax may change in any version.
- A stage lives in one file: a file that ends inside a stage stops the load at the `begin` line, and `inc` is rejected inside a stage, since the queued file loads after the current one.
- Stages do not nest.
- A module of a stage may join a schedule of an earlier, running stage, such as navigation nodes in a loop of low criticality. Its clients run from the `end` of its stage on. A schedule needs its period source by the `end` of the stage that defines it.

A file cut short inside a stage lacks the `end`, so the stage does not start. A file cut between two stages, or before an `inc` line, loads as complete.

```
begin boot 0.1
per uart_st uart3 pin_d08 pin_none dma_1_4 dma_none
mod - stdout uart_st
per sdcard_cs gpio_d02 pin_d02
per sdcard_spi spi3 pin_c10 pin_c12 pin_c11 dma_none dma_none
mod ext sdcard sdcard_spi sdcard_cs
end boot

inc /ext/nf/main.nfnet
```

The log and the SD card of the `boot` stage run also when the configuration on the SD card fails.

### Resource slots

The resources of a `per` line follow the slot order of the peripheral type. A slot that is not used takes `pin_none` or `dma_none`, where the peripheral allows it.

| Peripheral type | Peripherals (STM32)                                 | Slots                                     |
| --------------- | --------------------------------------------------- | ----------------------------------------- |
| `uart`          | `uart1` to `uart8`; STM32F4: `uart1` to `uart6`     | `tx`, `rx`, `dma_tx`, `dma_rx`            |
| `spi`           | `spi1` to `spi6`; STM32F4: `spi1` to `spi5`         | `sck`, `mosi`, `miso`, `dma_tx`, `dma_rx` |
| `gpio`          | `gpio_a00`, `gpio_a01`, ...                         | `pin`                                     |
| `timer`         | `tim1_ch1`, `tim1_ch2`, ...                         | `pin`, `dma`                              |
| `usb_vcp`       | `usb_vcp`, `usb_vcp2`                               | none                                      |
| `host_stdio`    | `host_stdio` (native only)                          | none                                      |
| `host_socket`   | `host_socket` (native only)                         | none                                      |

The nRF52840 has these peripherals. It has no `dma` resources: each peripheral has its own DMA, so an `spi` has no slots for it.

| Peripheral type | Peripherals (nRF52840)        | Slots              |
| --------------- | ----------------------------- | ------------------ |
| `uart`          | `uart0`, `uart1`              | `pin_tx`, `pin_rx` |
| `gpio`          | `gpio_0_00` to `gpio_1_15`    | `pin`              |
| `pwm`           | `pwm0_ch0` to `pwm3_ch3`      | `pin`              |
| `spi`           | `spi0` to `spi2`              | `sck`, `mosi`, `miso` |
| `usb_vcp`       | `usb_vcp`, `usb_vcp2`         | none               |

The pins are `pin_0_00` to `pin_0_31` and `pin_1_00` to `pin_1_15`, for P0.00 to P1.15. `gpio` offers all of them. `pin_tx` of `uart` and `pin` of `pwm` offer the 27 pins that the product specification does not limit to signals of 10 kHz.

The slots of `spi` offer these 27 pins and P1.13 to P1.15, where the nRF52840-DK routes the SPI of its Arduino header. The specification notes "low frequency I/O" for these three: signals up to 10 kHz. It gives no reason beside the note, and an `spi` there runs outside of it. On the nRF52840-DK, an SD card on these pins read 6000 blocks and stored a file of 1 MB at 8 MHz without an error. Where the wiring is free, use other pins.

The clock of an `spi` is the fastest of 125, 250 and 500 kHz, 1, 2, 4 and 8 MHz that the module accepts: an SD card runs at 8 MHz. `spi3` is not offered, since it can send corrupted data (Nordic errata, 198).

The RP2350, targets `rp2354b` and `rp2350a_4m`, has these peripherals. Both targets build and have not run on hardware.

| Peripheral type | Peripherals (RP2350)                  | Slots                                     |
| --------------- | ------------------------------------- | ----------------------------------------- |
| `uart`          | `uart0`, `uart1`                      | `tx`, `rx`                                |
| `spi`           | `spi0`, `spi1`                        | `sck`, `mosi`, `miso`, `dma_tx`, `dma_rx` |
| `gpio`          | `gpio_00` to `gpio_47`                | `pin`                                     |
| `pwm`           | `pwm0_a`, `pwm0_b` to `pwm11_b`       | `pin`                                     |
| `usb_vcp`       | `usb_vcp`, `usb_vcp2`                 | none                                      |

The resources each slot accepts are listed per peripheral in the hardware description of the family of the chip (`src/platform/*/<family>.nfchip`, see [Hardware descriptions](hardware_descriptions.md)).

The UARTs of the STM32F4 have no inverted levels: a module that asks for them, such as `fport`, gets a port with normal levels, and the log shows `[uart warning]: No inversion on F4, needs external inverter` once per configure. The receiver needs an external inverter on the line. The nRF52840 has no inverted levels either, and logs `[uart warning]: No inversion on nRF52, needs external inverter`.

`uart0` of the nRF52840 receives, `uart1` only transmits: its `pin_rx` takes `pin_none`. `uart0` offers the same pins for `pin_rx` as for `pin_tx`. A port without a reader transmits by DMA. When a module reads from `uart0`, the port transfers each byte by interrupt in both directions, and uses TIMER3 to find the end of a frame. The interrupt then takes 15 % of the CPU for a continuous stream at 420000 baud, and 2.5 % for the channel frames of `crsf` at 250 Hz.

The baud rate of the nRF52840 is 16 MHz divided by a whole number, from 1200 to 1000000 baud. The product specification lists 1200, 2400, 4800, 9600, 14400, 19200, 28800, 31250, 38400, 56000, 57600, 76800, 115200, 230400, 250000, 460800, 921600 and 1000000 baud. The port takes every other rate in this range as well, with the closest divisor: 420000 baud runs at 421052, measured on an nRF52840-DK.

A port refuses a baud rate that it cannot reach, and logs `[uart error]: Baud rate <n> out of range`:

| Chip     | Range of baud rates                                             |
| -------- | --------------------------------------------------------------- |
| STM32    | Clock of the bus of the port, divided by 65535 to 16            |
| nRF52840 | 1200 to 1000000                                                 |
| RP2350   | 9375000 (150 MHz divided by 16), divided by 65535 to 1          |

The module on a refused port decides what follows, also for the other reasons of a refusal, such as two modules on one port with different buffer sizes:

- `crsf` and `fport` stop the load with `Cannot configure serial port`.
- `stdout` and `nfcp` log `[stdout error]: Cannot configure serial port` or `[nfcp error]: Cannot configure serial port` and stay without the port. The load goes on, so another port keeps the board reachable. If the log has no other port, the line is lost.

The RP2350A, target `rp2350a_4m`, has `gpio_00` to `gpio_29` and `pwm0_a` to `pwm7_b`.

The UARTs of the RP2350 support inverted levels. They transfer by interrupt and take no DMA channel.

The two channels of an RP2350 PWM slice, `pwm<n>_a` and `pwm<n>_b`, share their rate, see [Rates of timers](#rates-of-timers). The driver sends no bursts: `dshot` and `dshot_bidir` are rejected with `No bursts`.

On RP2350 silicon revision A2, the internal pull-down does not pull a pin low (erratum RP2350-E9). Use an external pull-down of 8.2 kOhm or less. The log shows `[gpio warning]: No pull-down on A2, needs external 8.2 kOhm` when a module asks for the internal one.

An `spi` transfers over DMA with both `dma_tx` and `dma_rx` given, and by interrupt with `dma_none` in both. One stream alone is rejected: `Need both dma or none`. On the STM32F4 the DMA reaches SRAM only, so a module that sends from a constant in flash needs the interrupt.

### Errors

Loading stops at the first rejected line. The stage of the line does not start; the stages started before keep running, and tasks started by modules loaded before the line, such as the log, USB and the SD card, keep running. The log names file, line and reason, followed by the identity and the load status ([Device identity and load status](identity.md)):

```
[config error]: /int/boot.nfnet:5: Args 3, need 4
reset: power-on
build: 00873237713c1a90 27393be28749ea84d527971958a15952dc4fb90d
config: 0f3c...
load: stop /int/boot.nfnet:5: Args 3, need 4
```

A stop after a started stage is a degraded run. The log shows `loaded stage: <name>` at the `end` of each stage that starts, then `NodeFlight loaded` as for a complete load, followed by a warning that names the stage that did not start (`stop outside a stage` for a stop outside any stage, such as a file that cannot be opened). The reset cause, the identity lines, the memory usage and the task trace follow as after a complete load:

```
loaded stage: boot
[config error]: /ext/nav.nfnet:3: Unknown type foo


NodeFlight loaded
WARNING: DEGRADED, stage nav not started
reset: power-on
build: 00873237713c1a90 27393be28749ea84d527971958a15952dc4fb90d
config: 9a41...
load: degraded, stop /ext/nav.nfnet:3: Unknown type foo
memory usage: ...
```

The log reaches the user only if a started stage set up its output; otherwise the lines go nowhere. A stop before the first started stage prints the reset cause and the identity lines only, and nothing runs.

A line that needs more memory than is left stops the load in the same way, with the size that did not fit and the memory left:

```
[config error]: /ext/nav.nfnet:7: Out of memory: 65536 B, left 18200 B
```

The started stages keep running, with NFCP and USB, so a smaller configuration can be written over the file. It loads at the next start.

A module whose initialization fails may log a line of its own before:

```
[link error]: Dup source rx
[config error]: /int/boot.nfnet:6: Cannot init fport
```

The log shows lines only once a `stdout` module is loaded, so the log output is best defined first. The [native target](install.md#native-target) shows all lines on its standard output.

| Message                  | Meaning                                                                        |
| ------------------------ | ------------------------------------------------------------------------------ |
| `Cannot open, FR <n>`    | File cannot be opened; `<n>` is the FatFs `FRESULT`. Reported as line 0        |
| `Cannot read`            | Read error in the file                                                         |
| `Out of memory: <n> B, left <m> B` | The line needs a block of `<n>` bytes, `<m>` bytes are left          |
| `Line >509B`             | Line longer than 509 bytes                                                     |
| `Words >32`              | Line of more than 32 words                                                     |
| `Unknown instr <word>`   | First word is not an instruction                                               |
| `Args <n>, need <m>`     | `<n>` words after the instruction, `<m>` required                              |
| `Not in stage`           | `per`, `mod`, `sch`, `var` or `end` outside of a stage                         |
| `Inc in stage`           | `inc` inside a stage                                                           |
| `Begin in stage`         | `begin` inside a stage; stages do not nest                                     |
| `Bad stage name`         | `begin`: name not 1 to 31 bytes of printable ASCII (0x21 to 0x7e)              |
| `Bad version <v>`        | `begin`: version not of the form `<major>.<minor>`, two decimal integers       |
| `Version <v>, need <f>`  | `begin`: version `<v>` not supported by the firmware of version `<f>`          |
| `Dup stage <name>`       | `begin`: stage `<name>` begun before in the load                               |
| `End <name>, open <b>`   | `end`: the open stage is `<b>`                                                 |
| `No end <name>`          | The file ends inside stage `<name>`. Reported at its `begin` line              |
| `Unknown peripheral <p>` | `per`: no peripheral `<p>` on this chip                                        |
| `Bad resource <r>`       | `per`: resource `<r>` cannot fill its slot of the peripheral                   |
| `Bad int <word>`         | Not a decimal integer in the range of `int32_t`                                |
| `Bad float <word>`       | Not a decimal number, or beyond the range of `float`                           |
| `Bad bool <word>`        | Neither `true` nor `false`                                                     |
| `Prio <n>, 0<=x<8`       | `sch`: priority out of range                                                   |
| `Dup sch <name>`         | `sch`: schedule `<name>` defined before                                        |
| `Inc queue full`         | `inc`: 15 files wait in the queue                                              |
| `Unknown type <type>`    | `mod`: no module type `<type>`; `var`: no parameter type `<type>`              |
| `Unknown per <tag>`      | `mod`: no `per` line with tag `<tag>`                                          |
| `Unknown sch <name>`     | `mod`: no `sch` line with name `<name>`                                        |
| `Sch <name> has source`  | `mod`: schedule `<name>` has a period source from a module before              |
| `Unknown disk <name>`    | `mod`: no registered disk `<name>`                                             |
| `Dup disk <name>`        | `usb_msc`: disk `<name>` exported before; `sdcard`: a disk named `<name>`, in any case, registered before |
| `Disks >4`              | `sdcard`: 4 disks registered before, `int` included                            |
| `LUNs >2`                | `usb_msc`: 2 disks exported before                                             |
| `USB funcs >4`           | `usb_vcp`, `usb_msc`: 4 USB functions registered before                        |
| `USB itfs >n`            | `usb_vcp`, `usb_msc`: the functions need more than `n` USB interfaces          |
| `USB IN eps >n`          | `usb_vcp`, `usb_msc`: the functions need more than `n` IN endpoints            |
| `USB OUT eps >n`         | `usb_vcp`, `usb_msc`: the functions need more than `n` OUT endpoints           |
| `USB desc >256`          | `usb_vcp`, `usb_msc`: the functions need more than 256 bytes of descriptors    |
| `USB pins busy`          | `usb_vcp`, `usb_msc`: a USB pin is claimed by another resource                 |
| `Bad type <p>`           | `mod`: peripheral `<p>` of the `per` line is of another type than the argument |
| `Peripheral busy <p>`    | `mod`: peripheral `<p>` of the `per` line is in use by an earlier module, under any tag |
| `Resource busy <r>`      | `mod`: resource `<r>` is claimed by an interface created before                |
| `EXTI line <n> busy`     | `mod`: STM32: edge interrupt line `<n>` held by pin number `<n>` of another port |
| `Edge inputs >8`         | `mod`: nRF52840: 8 other pins hold the edge interrupt channels                 |
| `No rate <f> on <timer>` | `sch_timer`, `servo`, `dshot`, `dshot_bidir`: the timer cannot run at `<f>` Hz |
| `Other rate on <timer>`  | `sch_timer`, `servo`, `dshot`, `dshot_bidir`: a channel of the timer has another rate |
| `Other mode on tim<n>`   | `dshot_bidir`: STM32: a channel of the timer is used by another module; other modules: by `dshot_bidir` |
| `Fault handlers >16`     | `servo`: 16 modules with a fault handler defined before                        |
| `No bursts`              | `dshot`, `dshot_bidir`: RP2350: the `pwm` sends no bursts                      |
| `Cannot init <name>`     | `mod`: initialization of peripheral `<name>` or of module type `<name>` failed |
| `Bad <word>, need > 0`   | `der_f` and the [filters](filters.md): `cutoff`, `frequency`, `width` or `min` is 0, negative or not finite |
| `Every <n>, min 1`       | `print_f`: `every` below 1                                                     |
| `Channels <n>, 1<=x<=29` | `monitor`: number of channels out of range                                     |
| `Bad max_age, 0.001<=x<=60` | `heartbeat_monitor`: `max_age` in seconds out of range                      |
| `Bad max_age, 0<x<=60`   | `sch_monitor`: `max_age` in seconds out of range                               |
| `Sch <name> monitors itself` | `sch_monitor`: `schedule` and `monitored` are the same                     |
| `Buffer <n>, min <m>`    | `monitor`, `recorder`: buffer smaller than 32 samples of all channels, `<m>` bytes |
| `Monitors >255`          | `monitor`: 255 monitors defined before                                         |
| `No recorder name`       | `recorder`: `-` as instance name                                               |
| `Dup recorder <name>`    | `recorder`: recorder `<name>` defined before                                   |
| `Read-only disk <name>`  | `recorder`: disk `<name>` cannot be written, such as `int`                     |
| `Sch name >64B`          | `recorder`: schedule name longer than 64 bytes                                 |
| `Channels <n>, 1<=x<=255` | `recorder`: number of channels out of range                                   |
| `Decimation <n>, min 1`  | `recorder`: decimation below 1                                                 |
| `Unknown recorder <name>` | `rec_f`, `rec_b`, `rec_i`: no `recorder` line `<name>` before                 |
| `Recorder <name> started` | `rec_f`, `rec_b`, `rec_i`: the recorder belongs to an earlier stage           |
| `Channel name >64B`      | `rec_f`, `rec_b`, `rec_i`: link name longer than 64 bytes                      |
| `Channels ><n>`          | `rec_f`, `rec_b`, `rec_i`: the recorder has its `<n>` channels                 |
| `Dup channel <name>`     | `rec_f`, `rec_b`, `rec_i`: the recorder has the channel `<name>`               |
| `Freq <n>, 1<=x<=1000000` | `sch_sim`: frequency out of range                                             |
| `Pause <x> <y>, 0<=x<y`  | `sch_sim_pause`: start below 0, or end not above the start                     |
| `Pause <x> <y> overlaps` | `sch_sim_pause`: a pause of the schedule before overlaps                       |
| `No sch_sim <name>`      | `sch_sim_pause`: no `sch_sim` line for schedule `<name>` before                |
| `Bad channel name`       | `sim_in_f`, `sim_in_b`, `sim_out_f`, `sim_out_b`: name not 1 to 64 bytes of printable ASCII (0x21 to 0x7e)  |
| `Dup input <name>`       | `sim_in_f`, `sim_in_b`: input `<name>` defined before                                        |
| `Dup record <name>`      | `sim_out_f`, `sim_out_b`: recorded value `<name>` defined before                              |
| `Socket path in use`     | `host_socket`: a process listens on the path, or the file is not a socket      |
| `Socket path >107B`      | `host_socket`: path longer than 107 bytes                                      |
| `Socket error <n>`       | `host_socket`: the system refused the socket; `<n>` is `errno`                 |
| `Bad var name`           | `var`: name not 1 to 64 bytes of printable ASCII (0x21 to 0x7e)                |
| `Dup var <name>`         | `var`: parameter `<name>` defined before                                       |
| `Vars >65535`            | `var`: 65535 parameters defined before                                         |
| `Range <value>`          | `var`: `<value>` outside `<min>` to `<max>`, or `<min>` greater than `<max>`   |

`[link error]` lines come from links: during a `mod` line for a source or a link name, at the `end` of a stage for the resolution of its links. The resolution logs every link of the stage that fails; the first is the reason of the load status, `load: stop link: <reason>`, and the stage does not start. A schedule of the stage that no module drives stops the load after the links, as `load: stop sch: No period <name>`. A [filter](filters.md#limits) whose frequency does not fit the period of its schedule stops it there too, such as `load: stop sch: Cutoff too high, sch <name>`. After a started stage, both read `load: degraded, stop ...`.

| Message                      | Meaning                                               |
| ---------------------------- | ----------------------------------------------------- |
| `Bad name <name>`            | Link name not of the form `<module>.<output>`         |
| `Dup source <name>`          | Instance name `<name>` registered before              |
| `Unknown <module>.<output>`  | No instance `<module>`, or no output `<output>` of it |
| `Bad type <module>.<output>` | Output type differs from the type of the argument, or the size of a vector |
| `Unknown @<name>`            | No `var` line `<name>` before the `mod` line          |
| `Bad type @<name>`           | Parameter type differs from the type of the argument  |

## Links

A module output is a link source, named `<module>.<output>`: `<module>` is the [instance name](#instance-names) of the `mod` line, and `<output>` is an output name of the module type (an `output` node of its description `<file>.nfmod`). A module argument of type link takes such a name. An instance named `-` has no reachable outputs.

```
sch fast 0
mod rx fport rc fast
mod sum add_f fast rx.ch1 rx.ch2
mod acc int_f fast sum.out
```

Links are resolved at the `end` of their stage, so a `mod` line may refer to an instance defined further down in the stage, or in an earlier stage. A link to an instance of a later stage is unknown. An unknown link, or a link whose type differs from the argument, stops the load and logs the link name, such as `[link error]: Unknown rx.chan2`.

`add_f`, `and_b` and `or_b` take a list of links: `mod sum add_f fast rx.ch1 rx.ch2 rx.ch3`. The 32 words of a line leave room for 28. `and_b` and `or_b` need at least one; `add_f` without any gives 0.

### Instance names

The `<name>` of a `mod` line is one word of the line, and the firmware does not check it. `/` separates levels by convention, such as `ctrl/roll/kp`; the firmware gives it no meaning. Keep to the characters of a `var` name, printable ASCII (0x21 to 0x7e), with these exceptions:

- A `.` makes the outputs unreachable, since a link name splits at its first `.`.
- A leading `@` makes a link name read as a parameter.
- `-` alone gives an unnamed instance.

A name has no length limit of its own; the line limit of 509 bytes applies. Host tools keep to 64 bytes, as for `var` names. The firmware compares names whole, but cuts them in text:

- Task names, `md <type> <name>`, at 31 characters.
- Load reasons, such as `Unknown <name>.<output>`, at 47 characters.
- Log lines at 80 characters at most.

The name of an `sdcard` instance is also its volume name, with further restrictions:

- No `/`: NFCP `FILE` ends the volume name at the first `/`, and `EXPORT` rejects it.
- No `:` or `\`: FatFs reads `:` as the end of a drive number, and NFCP `FILE` rejects `\` in a path.
- Unique among the disks without regard to case, `int` included: the firmware does not check it.
- An NFCP `FILE` path holds at most 60 bytes, `/<name>/` included.

## Parameters

A `var` line defines a parameter: a named value that modules read like a link, and that can change at run time.

| Type    | `<value>`, `<min>`, `<max>` | Range                                    |
| ------- | --------------------------- | ---------------------------------------- |
| `float` | Decimal number              | `<min> <max>`, optional, both or neither |
| `int`   | Decimal integer, `int32_t`  | `<min> <max>`, optional, both or neither |
| `bool`  | `true` or `false`           | None                                     |

`<name>` is 1 to 64 bytes of printable ASCII (0x21 to 0x7e): no space, also not in quotes. `<value>` is the initial value. Without `<min> <max>` the range is the limits of the type.

A decimal number is an optional `-`, digits and an optional `.` followed by digits, at least one digit in all: `-1.25`, `.5` and `3.` are numbers, `1e3` and `+1` are not. A `float` word, here and in a `mod` line, takes the nearest `float` (IEEE 754 binary32) value, ties to even, from any number of digits; `-0` gives -0.0. A number that rounds beyond the largest `float`, about 3.4e38, is rejected.

A module argument of type link takes `@<name>` in place of a link name. The module receives a pointer to the value at initialization and reads every later write through it. The parameter type equals the argument type.

```
var roll_kp float 0.42 0 2
mod roll_p mul_f fast roll_err.out @roll_kp
```

`@<name>` resolves while the `mod` line loads, so the `var` line comes before its first use. A `var` line serves its own stage and the later ones; a stage may hold only `var` lines. The set of parameters is fixed at the end of the load, complete or stopped: until then, NFCP `PARAM` answers `BUSY`, and the modules of started stages read the initial values. A value is one word, written in place without synchronization with the schedules. A write checks type and range. NFCP `PARAM` lists, reads and writes the parameters at run time, in the order of the `var` lines, and reports their digest ([NFCP specification](nfcp-specification.md), section 7.6).

## Limits and extremes

`min_f` and `max_f` give the smaller and the larger of two values. `clamp_f` limits a value to an interval whose ends are links, so they can be params or change while the schedule runs:

```
var speed_max float 0.8 0 1
var speed_min float 0 0 1
mod speed clamp_f loop wanted.out @speed_min @speed_max
```

| Situation                               | Output of `min_f`, `max_f` | Output of `clamp_f` |
| --------------------------------------- | -------------------------- | ------------------- |
| An input or a limit is NaN              | NaN                        | NaN                 |
| An input is an infinity                 | Compared like a number     | The limit on that side |
| A limit is an infinity on its own side  | No such port               | No limit there      |
| `min` greater than `max`                | No such port               | `max`               |
| Before the first run                    | 0                          | 0                   |

- `clamp_f` equals `min_f(max_f(in, min), max)`. Limits that a graph calculates can cross by a rounding error; the output is then `max`, which differs from `min` by that error only.
- The modules have no memory: the run after a NaN gives a value again when the inputs are valid.
- A NaN stays visible until a module ends it. `dshot` stops the motor on a NaN, but `map_f` gives the lower end of its output interval, which can be a valid throttle. Put `map_f` before these modules, not behind them.
- For more than two values, connect several modules in a row.
- For limits that never change, `map_f` clips to constant ends.

## Selection

`select_f` passes one of two values, chosen by a bool: `on` while `sel` is true, `off` while it is false. Uses are manual and automatic operation, a value for a failsafe, and two sets of gains.

```
var speed_safe float 0
mod speed_used select_f loop rx.failsafe @speed_safe speed.out
```

The arguments after the schedule are `sel`, `on` and `off`. Here `sel` is `rx.failsafe`, so `speed_safe` passes during a failsafe.

- The chosen value passes unchanged, a NaN included. The other input has no effect, also if it is NaN.
- The output changes at once with `sel`, which gives a step when the two values differ.
- Before the first run, the output is 0, whatever `sel` is.
- For more than two values, connect several modules in a row.
- The module is no safety function: a motor stops by its permit, see [Arming](#arming), not by a value of 0.

## Hold

`hold_f` follows a value while a bool is true, and keeps the last value while it is false. `hold_b` and `hold_i` do the same for a bool and an int. Uses are the offset of a sensor, measured while a switch is on, and the last good value of a signal:

```
mod gyro_offset hold_f loop gyro_mean.out @calibrate
mod gyro_x sub_f loop mpu.gyro_x gyro_offset.out
```

The arguments after the schedule are `in` and `follow`.

- The value passes unchanged, a NaN included, and a NaN is kept like any other value.
- Until `follow` has been true in a run, the output is 0 or false. The value is not stored: it is gone after a restart.

## Integrators

`int_limit_f` integrates a value between two limits, for example for the I part of a controller. The gain and the limits are params here, so NFCP can tune them:

```
var ki float 0.5
var i_min float -0.3
var i_max float 0.3
mod i_in mul_f loop err.out @ki
mod i_part int_limit_f loop i_in.out disarmed.out - @i_min @i_max
```

The arguments after the schedule are `in`, `reset`, `start`, `min` and `max`. Each run takes these steps:

1. While `reset` is true, the sum is `start`, or 0 with `-` in its place. Otherwise, `in` times the period of the schedule is added.
2. The sum is limited to the interval from `min` to `max`, by the rule of `clamp_f` ([Limits and extremes](#limits-and-extremes)).

| Situation                          | Output                                                          |
| ---------------------------------- | --------------------------------------------------------------- |
| Sum at a limit                     | Leaves it in the first run with a step in the other direction   |
| `min` greater than `max`           | `max`                                                           |
| NaN or infinity at `in`            | Nothing is added; the limits still apply                        |
| The same during a reset            | `start`: a reset does not read `in`                             |
| NaN at `min` or `max`              | NaN in that run; the sum inside is kept                         |
| NaN at `start`                     | The same during a reset, otherwise no effect                    |
| Before the first run               | 0, also if the limits exclude 0                                 |

- The reset acts as long as `reset` is true, not only when it changes. A controller that takes over from manual operation without a jump has the manual value at `start` until then.
- The sum starts at 0, not at `start`. For another start value, `reset` is true in the first run.
- With an infinity at `start`, or a sum above the largest `float`, and no limit in that direction, the output is an infinity in that run, and the sum inside is kept.

`int_f` integrates without limits and without a reset, and a NaN at its input stays in the sum. `int_wrap_f` wraps its sum into an interval, for the phase of a wave.

A `float` near 0.4 changes in steps of 3e-8, so an addition of less than half of that is lost. The three integrators keep what the rounding of the sum takes in a second `float`, and add it in the next run: a slow loop on a fast schedule integrates small errors as well. The output is the rounded sum. A reset of `int_limit_f` and a limit that applies clear the second `float`.

## Derivatives

`der_f` gives the rate of change of a value, for example for the D term of a controller. A derivative amplifies noise at high frequencies, so the module always contains a low-pass of first order. The last word is its cut-off frequency in rad/s, a constant; 50 Hz are 314 rad/s:

```
mod rate der_f loop pos.out 314
```

The noise of the output depends on the cut-off frequency, and hardly on the rate of the schedule. A lower cut-off frequency gives less noise and more delay. Calculated for noise with a standard deviation of 0.01 at the input:

| Schedule | Cut-off | Noise of a plain difference | Noise of `der_f` | Output after a step of 1, plain and `der_f` | Delay of a signal of 5 Hz |
| -------- | ------- | --------------------------- | ---------------- | ------------------------------------------- | ------------------------- |
| 1 kHz    | 20 Hz   | 14.1                        | 1.2              | 1000 and 118                                | 14.1 degrees              |
| 1 kHz    | 50 Hz   | 14.1                        | 2.9              | 1000 and 270                                | 5.8 degrees               |
| 1 kHz    | 100 Hz  | 14.1                        | 5.3              | 1000 and 467                                | 3.0 degrees               |
| 8 kHz    | 100 Hz  | 113                         | 6.2              | 8000 and 604                                | 2.9 degrees               |

- Choose the cut-off frequency well above the bandwidth of the control loop, and at most a fifth of the rate of the schedule.
- In a controller, take the derivative of the measured value, not of the error. A step of the set point otherwise gives a peak at the output.
- Where a sensor measures the rate itself, as a gyro does, use it in place of a derivative of the angle.
- An angle that wraps gives a peak at the wrap: the module does not know the range of the angle.
- For steeper filtering, put a low-pass before the module, see [Filters](filters.md).
- A run with a NaN or an infinity at the input is skipped, and the next step counts as one period. While runs are skipped, the slope reads too high: about 1.28 times with 22 % of them skipped.

## Radio receivers

A radio receiver is a module on a `serial` interface. It can trigger a schedule at each frame of channels:

```
per rc uart6 pin_g14 pin_g09 dma_none dma_none
sch radio 2
mod rx crsf rc radio 250
```

| Module  | Protocol | Serial port                                                | Outputs beside the channels and `failsafe`, `signal_loss` |
| ------- | -------- | ---------------------------------------------------------- | --------------------------------------------------------- |
| `crsf`  | CRSF, as of ExpressLRS and Crossfire receivers | 420000 baud, normal levels, one wire per direction | `link_quality`, `rssi_dbm`, `snr`, `force_disarm` |
| `fport` | FrSky F.Port                                   | 115200 baud, inverted levels, half duplex          | `rssi`                            |

`crsf` is tested with an ExpressLRS receiver at 250 Hz (2026-12-28).

`crsf` also runs on `uart0` of the nRF52840, tested with generated frames at 250 and 1000 Hz (2026-12-28). `fport` does not receive there: the UART has no inverted levels and no half duplex.

The channels, `failsafe` and `signal_loss` have the same names and scale in both modules, so a graph changes receiver with its `per` and `mod` line. `ch1` to `ch16` are analog, of type `float`: full travel of the transmitter gives -1 to 1, the center 0. Travel that the transmitter extends beyond that is clamped. `ch17` and `ch18` exist in `fport` only; they are digital, of type `bool`. CRSF has no digital channel: ExpressLRS sends a switch as a number in an analog channel, also the arming switch in `ch5`. The signal strength has a name per module, as its scale differs: `rssi` is a value from 0 to 255, `rssi_dbm` is in dBm.

- `<frequency>` of `crsf` is the packet rate that the transmitter is set to, 25 to 1000 Hz for ExpressLRS. It sets the nominal period of the schedule; the receiver does not tell its rate.
- An ExpressLRS receiver sends nothing for a packet that it misses, and stops sending channels when the link is lost. `crsf` sets `signal_loss` after 100 ms without channels and `failsafe` after 1 s, and triggers the schedule every 100 ms in the meantime. The channels keep their last values, so the graph has to act on the two outputs. `fport` sets both after 50 ms without data, and takes them from the receiver otherwise.
- `force_disarm` of `crsf` is true for one run of its schedule after the command Force Disarm of the protocol. The module disarms nothing itself: lead the output through a `not_b` to the `run_criteria` of an `arming_gate`, with all lines on the same schedule and after the line of `crsf`. One run is enough, the gate then needs the whole sequence again. Which transmitters send the command is not known, so it does not replace an arming switch.
- ExpressLRS sends the link quality in `ch15` and the signal strength in `ch16`, unless its link has 16 channels.

### Switches

`threshold_f` turns a switch on an analog channel into a bool, and `and_b`, `or_b` and `not_b` combine bools. `and_b` and `or_b` take one or more inputs:

```
mod sw_light threshold_f radio rx.ch7 0 0.2
mod link_ok not_b radio rx.failsafe
mod light and_b radio sw_light.out link_ok.out
```

`sw_light.out` is true above 0.1, false below -0.1 and unchanged between. A switch with three positions takes two instances, with the levels -0.5 and 0.5. The channels keep their last values when the link is lost, so a switch counts only together with `failsafe` or `signal_loss`: `light.out` is false during a failsafe. A bool does not arm a motor, see [Arming](#arming). All outputs are false before the first run of the schedule. The modules of a schedule run in the order of their `mod` lines, so a line after its inputs uses the values of the same run.

A NaN at the input of `threshold_f` gives false. With a level below every valid value, the output tells whether a calculated value is a number: `mod x_ok threshold_f loop x.out -1000000 0` is false for a NaN, and also for an infinity below 0, but true for one above.

## Arming

A link of type `arming` carries a permit: the right to move a motor or another output that can hurt. A permit is valid for 200 ms from its issue. The module that issues it renews it on each run of its schedule, so its consumers disarm at the next run after a disarm, and 200 ms after the issuing module stops for any other reason. The type connects to no other type: a `bool` is not a permit, no `var` has the type, and a monitor or a recorder shows a permit only through `arming_to_bool`.

`arming_gate` issues permits after a sequence: both switches are off, then `pre_arm` turns on, then `arm`. True is good for each of its inputs:

| Input          | Meaning                                                                    | When it counts |
| -------------- | -------------------------------------------------------------------------- | -------------- |
| `pre_arm`      | Switch. Off, then on, before each arming, and still on when `arm` turns on | Before arming  |
| `arm`          | Switch. Turning on arms, off disarms                                       | Always         |
| `arm_criteria` | Arming is allowed, such as with a low throttle and a sensor that is ready  | In the run in which `arm` turns on |
| `run_criteria` | The system is healthy, such as a link without failsafe                     | Always. False disarms and prevents arming |

A disarm for any reason and a refused arming block the gate, as does the start. It is ready again after a run with both switches off and `run_criteria` true, so each arming needs the whole sequence.

```
mod sw_arm threshold_f radio rx.ch5 0 0.2
mod sw_pre threshold_f radio rx.ch6 0 0.2
mod thr_up threshold_f radio rx.ch3 -0.95 0.02

mod thr_low not_b radio thr_up.out
mod link_ok not_b radio rx.failsafe

mod gate arming_gate radio sw_pre.out sw_arm.out thr_low.out link_ok.out
```

| Situation                                             | Effect in this graph                                  |
| ----------------------------------------------------- | ----------------------------------------------------- |
| `arm` off                                             | Disarmed at the next run                              |
| `pre_arm` off while armed                             | None                                                  |
| Both switches turn on in the same run, such as a transmitter that is switched on with them on | Not armed until both have been off |
| Failsafe while armed                                  | Disarmed. The whole sequence is needed again, also when the link comes back |
| `arm` turns on with the throttle up                   | Not armed, also not when the throttle goes down later. The whole sequence is needed again |
| Throttle up once armed                                | None                                                  |
| `pre_arm` stays on after a disarm                     | Not armed by `arm`, until both switches have been off |
| The schedule `radio` stops                            | The permit ends after 200 ms. `dshot` sends stop from then on |
| The schedule `radio` runs again after 200 ms or more  | Not armed, from each step of the sequence. The whole sequence is needed again |
| The schedule `radio` runs again after less than 200 ms | None                                                 |

- Several criteria go through an `and_b` in front of the input. An output that has no value yet is false, so a module that has not run prevents arming.
- `arm_criteria` and `run_criteria` have no default. A graph without a condition links a `var` that is true, which makes the choice visible.
- A criterion from another schedule keeps its last value when that schedule stops, also true. A [heartbeat of the schedule](#heartbeat-of-a-schedule) belongs to `run_criteria` then.
- The schedule of the gate runs more often than every 200 ms, else the gate never arms. `crsf` triggers its schedule every 100 ms without frames, `fport` every 50 ms.
- The end of a permit relies on the microsecond counter of the chip. If it stood still while schedules run on, a permit would not end by itself, and only a disarm by the issuing module would stop the outputs.
- A permit protects against a wrong or stuck link, not against a wrong decision: a receiver module that keeps reporting a switch as on, without a failsafe, keeps the gate armed.

`arming_always` and `arming_from_bool` issue permits without the sequence. They are of the class `dangerous`, carry a warning in their description, and write a line to the log at the load. Motors can start as soon as the netlist is loaded or a switch is found on. They suit a device that no one can get hurt by, or a test bench.

### Heartbeat of a schedule

A module writes its outputs on the runs of its schedule. If the schedule stops, the outputs keep their last values, also one that says that all is well. A link of type `heartbeat` shows another schedule, also one of another [stage](#stages), whether the first one still runs. The source is the last module of the monitored schedule, the monitor is in the schedule that reads:

```
mod control_beat heartbeat_source control
mod control_ok heartbeat_monitor radio control_beat.out 0.01
```

| Module                   | Schedule      | Function                                                             |
| ------------------------ | ------------- | -------------------------------------------------------------------- |
| `heartbeat_source`       | The monitored one | Issues a heartbeat on each run                                   |
| `heartbeat_source_gated` | The monitored one | Issues a heartbeat on each run in which its input `healthy` is true, and revokes it on the others |
| `heartbeat_monitor`      | The reading one | `healthy` is true while the heartbeat is younger than `max_age`     |

`control_ok.healthy` is false before the first run of `control`, and once its last run is 0.01 s old. It belongs to the `run_criteria` of the gate, or selects between a value of `control` and a fallback with `select_f`.

A heartbeat proves:

- The source ran less than `max_age` ago. With the source as the last module of its schedule, that run was complete.
- With `heartbeat_source_gated`, `healthy` was true in that run.

A heartbeat does not prove:

- That the values of the monitored schedule are right. The source sees a run, not its results.
- That modules after the source ran. A later stage that adds modules to the schedule adds them after the source.
- Anything while the monitor itself stands still: `healthy` then keeps its last value, also true. **A schedule that is triggered by the monitored one, such as through `sch_decim`, stops with it, so a monitor in it never reports the stop, nor does one in the monitored schedule itself.** Such a configuration loads. The monitor needs a schedule with a trigger of its own. With the gate on the schedule of the monitor, its permit ends after 200 ms in that case. A `servo` there repeats its last pulse.

Properties of the monitor:

- `max_age` is 0.001 to 60 s, rounded to 1 ms. It is at least the longest time between two runs of the source plus 1 ms, as the monitor compares whole milliseconds; a lower value gives false between the runs.
- The time from a stop to the change of `healthy` is up to `max_age` plus one period of the monitoring schedule.
- Zeroed or overwritten memory is no heartbeat. A heartbeat that is too old stays too old if one of its two words changes.
- The time wraps after 2^32 ms: once the monitored schedule has stood still for 49.7 days, `healthy` is true again for the time `max_age`.

A heartbeat is no permit: the types `heartbeat` and `arming` do not connect, so a heartbeat arms nothing. A configuration without a monitor loads. Whether a value from another schedule needs one is the decision of the project.

### Monitor of a schedule

A module writes its outputs on the runs of its schedule. If the schedule stops, the outputs keep their last values, also one that says that all is well. `sch_monitor` checks from a second schedule whether the first one still runs:

```
mod control_ok sch_monitor radio control 0.01
```

`control_ok.healthy` is true while the last run of `control` is not older than 0.01 s, checked on each run of `radio`. It is false before the first run of `control`, and for as long as `control` stays stopped. The output belongs to the `run_criteria` of the gate.

- The time from a stop to the change of the output is up to `max_age` plus one period of the monitoring schedule.
- **If the monitoring schedule stops as well, `healthy` keeps its value.** With the gate on the same schedule, its permit then ends after 200 ms.
- The module sees that a schedule runs, not whether its values are right.

## Motors with DShot

`dshot` drives one ESC on a timer channel with a pin and a DMA stream, with one frame on each run of its schedule. Rates are 300 and 600 kbit/s. The channels of one timer have the same rate.

`dshot` and `dshot_bidir` do not run on the nRF52840 and the RP2350, whose `pwm` has no bursts. The log shows `[pwm error]: No bursts` on the nRF52840, and a `[config error]` with `No bursts` on the RP2350.

**A throttle of 0 turns the motor**, at the lowest speed. The motor stops without a valid permit on `armed`, which comes from the gate of [Arming](#arming):

```
per motor_1 tim3_ch3 pin_b00 dma_1_7

mod throttle map_f radio rx.ch3 -1 1 0 1

mod - dshot motor_1 motor throttle.out gate.out 600
```

| Situation                                      | Output                                                       |
| ---------------------------------------------- | ------------------------------------------------------------ |
| After the load, before the schedule `motor` runs | Low, no frames                                             |
| The first 3 s of the schedule                  | Stop, whatever the permit says. The ESC arms itself on these frames |
| No valid permit                                | Stop                                                         |
| Valid permit                                   | Throttle: 0 gives the value 48 of DShot, 1 gives 2047        |
| Valid permit, throttle NaN                     | Stop                                                         |
| The schedule does not run                      | No frames. The ESC stops the motor by its own [failsafe](#failsafe-of-the-esc) |

Limits:

- Each frame checks the permit. So a disarm stops the motor with the next frame after the run of the gate, and a gate that stops running stops it after 200 ms.
- AM32 arms after 1 s of stop frames, and hears nothing during its start tune of 0.6 s or more. An ESC that gets its power later than the first 3 s, and a permit that is valid already, as from `arming_always`, do not go together: the ESC gets no stop frames and does not arm.
- A gate that arms within the first 3 s lets the motor start at the end of them.
- The permit covers `dshot` and `dshot_bidir` only. `servo` has no input for it, so an ESC on servo pulses is not protected.
- The commands of DShot are not supported.

`dshot` is tested with an ESC at rate 600 with a schedule of 1 kHz, on the four motor outputs of the [Holybro Kakute F7 HDV](kakute-f7-hdv.md), without propellers and with a throttle of at most 6.7 % on all four (2026-12-29). The motors start with a permit, and stop when it ends. Rate 300, other rates of the schedule and a throttle above 12 % are not tested with an ESC.

### Failsafe of the ESC

An ESC that gets no frames stops the motor by itself, after 0.5 s with AM32. `dshot` and `dshot_bidir` rely on it: each run of the schedule sends one frame, the hardware repeats none, and a schedule that stops leaves the wire idle. For the ESC this is the same as a broken signal wire, which has to be safe too.

- The device needs ESCs with this failsafe. The firmware cannot check it, and has no replacement for it.
- Until the timeout of the ESC, the motor runs on with the last throttle.
- A motion sensor (`motion_mpu6500`, `motion_mpu6000`) runs its schedule for good samples only. While its SPI transfers fail, a `dshot` on this schedule sends no frames. The log has `[sensor error]: Failed SPI transfers of <chip>: <count>`, at most once per second.
- Test it before the first flight, without propellers: the motor stops when the signal wire is disconnected while it runs.
- In a test on one output of the Kakute F7 HDV, the frames ended while the motor ran, and the ESC stopped it in less than 2 s, judged by eye (2026-12-29). The exact time is not measured, and a disconnected signal wire is not tested.
- The failsafe acts only when the frames end. While the schedule runs, `dshot` sends frames, and the permit decides between throttle and stop.

### Speed of the motor

`dshot_bidir` drives an ESC as `dshot` and reads the speed of the motor from the same wire (bidirectional DShot). The STM32 supports it, on a pin that is no complementary output (`CHxN`); on other chips a configuration with this module stops loading.

```
mod m1 dshot_bidir motor_1 motor throttle.out gate.out 600 7
```

The last word is the number of pole pairs: 7 for a motor with 14 magnets. `m1.speed` is the speed in rad/s. `m1.valid` is false after a run without a valid answer, and `m1.speed` keeps its last value then.

- The channels of a timer turn from sending to receiving together. All modules on one timer are `dshot_bidir`, with the same rate and the same schedule.
- A frame and its answer need a period of the schedule of at least 95 µs at rate 600 and 155 µs at rate 300. So 8 kHz needs rate 600.
- The checksum of the answer has 4 bits. A disturbed answer can pass it with a wrong speed, so a filter or a controller on `speed` has to stand single wrong values.

`dshot_bidir` is tested with an ESC on motor output 1 of the Kakute F7 HDV, at rate 600 with a schedule of 1 kHz, without a propeller and with the throttle limited to 12 % (2026-12-29). It read 1640 to 2140 rpm, and 0 with the motor stopped. `valid` was true in all samples while the motor ran, with 2 samples per second, so single missed answers are not excluded. The speed is not compared with another measurement. Rate 300, other rates of the schedule and more than one `dshot_bidir` at a time are not tested with an ESC.

## Servos

`servo` sends the pulses of a servo at 50 Hz. The value -1 gives 1 ms, 0 gives 1.5 ms and 1 gives 2 ms:

```
per pwm_1 tim2_ch1 pin_a00 dma_none
mod - servo pwm_1 control position.out
```

| Situation                            | Output                                                   |
| ------------------------------------ | -------------------------------------------------------- |
| From the `mod` line to the first run | Low, no pulses, also when the stage fails after the line |
| Each run of the schedule             | Pulses of the value, from the next period of 20 ms on    |
| The schedule does not run any more   | Pulses of the last value                                 |
| The firmware halts after a fault     | Low, no pulses, until a reset. A running pulse ends early |

- The first pulse has the first value of the configuration, and a servo that has power moves to it. Most servos do not hold a position without pulses.
- `servo` has no input for a permit, see [Motors with DShot](#motors-with-dshot).
- With a debugger connected, a failed assert stops the core before the fault handler runs, and the pulses go on. See [Fault handlers](module_structure.md#fault-handlers).

## Pins

`gpio_out` sets a pin from a bool, `gpio_in` reads a pin as a bool, both on each run of a schedule:

```
per led gpio_b07 pin_b07
per button gpio_c13 pin_c13

mod user gpio_in button slow none false
mod - gpio_out led slow user.out false
```

The last word of both is `active_low`: `true` for a pin whose low level means on. `gpio_out` drives the pin to its off level from the load until the first run of the schedule, so an active-low relay does not switch on at the start. Until the load reaches the `mod` line, the pin is an input and floats; an external resistor holds a relay off in that time. `gpio_in` takes the pull resistor of the chip as `none`, `up` or `down`. It has no interrupt and no debouncing: it misses a pulse between two runs, and a bouncing contact shows as it is at each run.

## Rates of timers

The channels of a timer share its clock and its period, so all of them have the same rate. That holds for the timers of the STM32, the PWM units of the nRF52840 and the PWM slices of the RP2350. The first `mod` line on a timer sets the rate, and a line with another rate stops the load with `Other rate on <timer>`.

The timer runs at the closest rate that its divider and its counter have, and the log shows it:

```
[timer]: tim4 rate 7000.03 Hz, wanted 7000
```

| Chip     | Log line and `<timer>` | Lowest rate                       |
| -------- | ---------------------- | --------------------------------- |
| STM32    | `[timer]`, `tim<n>`    | 1 Hz                              |
| nRF52840 | `[pwm]`, `pwm<n>`      | 4 Hz                              |
| RP2350   | `[pwm]`, `pwm<n>`      | 9 Hz                              |

`sch_timer` gets a rate within 0.5 % of the wanted one. The error grows with the rate: up to 1 kHz it is below 0.01 %. The nominal period of the schedule is that of the rate in the log, so integrators and filters calculate with the rate that the timer has.

A rate that the timer does not have stops the load with `No rate <f> on <timer>`. For a slow schedule, below about 10 Hz, divide a faster one with `sch_decim`.

## PWM units of the nRF52840

The `pwm` peripherals of the nRF52840 are 4 units, `pwm0` to `pwm3`, of 4 channels each.

- The clock is 16 MHz divided by 1, 2, 4, 8, 16, 32, 64 or 128, and the period 3 to 32767 ticks. The driver takes the smallest divider whose period fits: 300 Hz is 16 MHz / 2 / 26667, 4 millionths low.
- A period holds one pulse. Bursts are rejected.
- `servo` runs on it. Its unit then has a period of 20 ms, so `sch_timer` needs another unit.

`sch_timer` takes a channel without a pin:

```
per tim_control pwm3_ch0 pin_none
mod - sch_timer tim_control control 1000
```

Schedules with different rates need channels of different units.

## Schedule timing

Every schedule measures, from the start of its stage, the execution time of each run (all its modules, and the monitors and recorders that sample it) and the period between the starts of two runs. The configured rate of the source is nominal, not enforced. The task printout in the log, 1 s after start and then every 10 s, has one line per schedule:

```
....schedule ......runs ..period .....max ....exec .....max
fast                500     2124     2165        0        1
```

| Column   | Meaning                                      |
| -------- | -------------------------------------------- |
| `runs`   | Runs since start, saturates at 2^32 - 1      |
| `period` | Last period, in microseconds                 |
| `exec`   | Last execution time, in microseconds         |
| `max`    | Maximum of the column before it, since start |

The maximum is never reset and includes the first runs after start. `-` marks a figure without a value: the period needs two runs, the execution time one. Durations are valid below 2^32 us (about 71 minutes). In a [simulation](simulation.md) the periods are in simulated time, and the execution times are those of the build machine.

## Lost bytes of a serial port

The same printout ends with a line for each serial port that has lost received bytes since the start:

```
[serial warning]: Lost bytes on usart3: 12
```

A byte is lost when the module reads too slowly and the buffer of the port is full, or when the interrupt of the port comes too late and the receiver overruns. An overrun counts as one byte, but can be more. The ports of the STM32, the nRF52840 and the RP2350 count. A USB port loses none: the host waits.

## Monitors

A `monitor` line reserves memory for streaming values to a host over NFCP:

```
mod mon_fast monitor 16 8192
mod mon_slow monitor 4 1024
```

The arguments are the most channels of a stream, 1 to 29, and the size of the buffer in bytes. The line names no schedule and no values: the host picks both at run time, among all schedules, module outputs and `var` parameters of the loaded configuration ([NFCP specification](nfcp-specification.md), section 7.4). One monitor streams one schedule at a time, so sampling two schedules at once takes two lines. The line needs no order relative to the `nfcp` line, and serves every `nfcp` instance, one at a time.

Each line takes its memory from the heap at load, for good:

| Part                              | Bytes          |
| --------------------------------- | -------------- |
| Buffer                            | `<buffer>`     |
| Channels                          | 8 per channel  |
| Task with its stack, bookkeeping  | About 1400     |

A sample of n values takes 8 + 4 × n bytes of the buffer. The buffer holds the samples while the link is busy: 8192 bytes hold 340 samples of 4 values, 42 ms at 8 kHz. A sample that finds the buffer full is dropped, and the host sees the gap. The smallest buffer is 32 samples of all channels, 32 × (8 + 4 × `<channels>`) bytes: 384 for 1 channel, 768 for 4, 2304 for 16 and 3968 for 29.

A monitor that does not stream takes no execution time. A streaming one adds its sampling to each run of its schedule, and sends at a priority below every schedule.

## Recorders

A `recorder` line records samples of a schedule in files on a disk, without a host. The lines `rec_f`, `rec_b` and `rec_i` after it, in the same stage, add its channels: a `float`, a `bool` and an `int`, each a module output or a `var` parameter.

```
mod rec recorder fast ext 4 49152 1 @rec_run
mod - rec_f rec gyro.gyro_x
mod - rec_f rec sum.out
mod - rec_b rec rx.armed
```

| Argument     | Meaning                                                                                       |
| ------------ | --------------------------------------------------------------------------------------------- |
| `schedule`   | Schedule that is sampled, after its last module                                               |
| `disk`       | A registered disk that can be written, such as the instance name of an `sdcard` line before    |
| `channels`   | Most channels, 1 to 255                                                                       |
| `buffer`     | Size of the ring in bytes, at least 32 samples of all channels                                |
| `decimation` | Runs of the schedule per sample, from 1                                                       |
| `run`        | A `bool` link that starts and ends the recordings, or `-`                                     |

A channel has the name of its link, `gyro.gyro_x` or `@gain`, of at most 64 bytes and once per recorder. The recorder needs an instance name. One without channels logs `[recorder error]: No channels <name>` at the start of its stage, and never records.

### Files

Each recording is a file `/<disk>/rec/<number>.nfrec` in the [record format](record_format.md). The number has 5 digits and is one above the highest in the directory, so the order of the numbers is the order of the recordings, and the gap of a removed file stays. The load creates the directory if it is missing: a card can take longer for this than the ring lasts. If the disk fails at that time, or the USB host has it, the load goes on, and the start of a recording creates the directory. After `99999.nfrec`, a start fails until that file is removed. The files have no useful time: the firmware has no clock.

Read a file with NFCP `FILE`, over USB or from the card, and convert it on the host:

```sh
tools/nfrec.py info 00001.nfrec
tools/nfrec.py to-csv 00001.nfrec 00001.csv
```

### Start and end

The recorder reads `run` once per run of the schedule, at the position of its line among the modules: place the line after the module that computes `run`.

- `run` changes to `true`: the sample of this run is the first of a new file.
- `run` changes to `false`: the sample of the run before is the last one. A `true` of a single run gives a file of one sample.
- `run` changes back to `true` while the task still writes the end of the last file: the next file starts at the first run after that file is closed. A `true` that begins and ends in this time is lost, as is a change that ends between two runs.
- Before the end of the load, complete or stopped, `run` counts as `false`: the header holds the final config digest. A `run` that is `true` at the end of the load starts a recording then.
- `-` records from the end of the load on, for good.

A recorder whose stage did not start gives no file.

At the end of a recording the log shows the file, its samples and the samples that found the ring full:

```
recorded /ext/rec/00007.nfrec: 80000 samples, 0 dropped
```

### Memory and buffer size

Each line takes its memory from the heap at load, for good:

| Part                                                | Bytes                                        |
| --------------------------------------------------- | -------------------------------------------- |
| Ring                                                | `<buffer>`                                   |
| `channels`                                          | 12 per channel, and twice the name of each used one |
| Task with its stack, block for writes, bookkeeping   | About 19800, and 4 per channel above 14      |

The ring holds the samples while the disk is busy: also at the start, while the task searches the directory and creates the file. The specification lets an SD card block a write for 250 ms, and an SDXC card for 500 ms; an SDHC card of 2015 blocked for up to 1.4 s, about every 20 s at 192 kB/s. A sample of n channels takes 8 + 4 × n bytes, so the ring needs

    buffer = (8 + 4 × n) × rate / decimation × delay

4 channels at 8 kHz give 24 bytes × 8000 / s = 192 kB/s; a delay of 250 ms needs 48000 bytes. A `decimation` of 4 needs 12000. A sample that finds the ring full is dropped. The file shows the gap in its sample numbers, and the times after it stay correct.

Give the `spi` of the card both DMA streams. With `dma_none`, an interrupt per byte of the card delays every schedule: on the NUCLEO-F722ZE, a schedule at 8 kHz lost 7 % of its runs during a recording, and none with DMA. The lost runs are no gap in the file, as the sample numbers count the runs that took place; the times of the samples show them.

A recorder adds its sampling to each run of its schedule while it records. Its task writes blocks of 16 KiB at a priority below every schedule and above `nfcp`.

### Loss of power and restart

The task completes the file on the disk every 1 s. After a loss of power, an NFCP `MGMT RESET` or any other restart during a recording, the file holds the samples up to the last completion: it misses about the last 1 s, more by the time that the disk was busy. The size of the blocks for writes adds nothing to this: the completion also writes a block that is not full. The restart does not close the file. The disk can keep a few blocks that no file uses.

### USB export and other access

A recording holds the disk: NFCP `FILE EXPORT` gets `BUSY` until the file is closed, always with `-`. NFCP `FILE` keeps working on the disk meanwhile. `REMOVE`, `RENAME` and `OPEN` for writing of the file that is being recorded get `BUSY` until it is closed. The file can be read, and holds the samples up to the last sync.

### Errors

An error ends the recording with one line in the log. The recorder releases the disk, and starts again at the next change of `run` to `true`; with `-` it records no more until a restart.

| Message                                            | Meaning                                                                     |
| -------------------------------------------------- | --------------------------------------------------------------------------- |
| `[recorder error]: Disk exported <disk>`           | The USB host has the disk at the start                                       |
| `[recorder error]: Disk full <file>`               | No space on the disk. The file keeps the samples that fit                    |
| `[recorder error]: No number left <directory>`     | `99999.nfrec` exists                                                        |
| `[recorder error]: Cannot write <file>, FR <n>`    | `<n>` is the FatFs `FRESULT`: 1 for a failed write, 3 for a missing card     |
| `[recorder error]: No channels <name>`             | The recorder has no `rec_f`, `rec_b` or `rec_i` line                        |

A FAT volume holds files of up to 4 GiB; a recording that reaches it ends with `Disk full`.

## Log over USB

`usb_vcp` and `usb_vcp2` are two serial ports on the USB connector of the chip (CDC ACM), available on STM32F4, STM32F7, nRF52840 and RP2350. On the host each appears as a serial device, such as `/dev/ttyACM0` on Linux, with the interface name `NodeFlight port 1` (`usb_vcp`) and `NodeFlight port 2` (`usb_vcp2`). They take no arguments. On the STM32 they use the pins `pin_a11` and `pin_a12`; the nRF52840 and the RP2350 have dedicated USB pins, and the ports claim no pin resource. Each can be created once. The ports are independent: each has its own buffers and its own terminal state.

The device numbers its interfaces in the order of registration, which is the order of the `per` lines (and `mod` lines of `usb_msc`) in `boot.nfnet`, whichever of `usb_vcp` and `usb_vcp2` a line names. Each port takes two interfaces, so on Linux the first port created is `/dev/serial/by-id/usb-NodeFlight_<target>_<id>-if00` and the second `-if02`; a `usb_msc` line after both has `-if04`. Swapping two lines swaps the suffixes, and the name of the interface (`NodeFlight port 1` or `2`) stays with the peripheral. The example keeps NFCP on `-if00` by creating it first:

```
per ser_usb usb_vcp
mod - nfcp ser_usb
per usb_log usb_vcp2
mod - stdout usb_log
```

A log alone on one port needs only the last two lines, with `usb_vcp`.

Each port uses two IN endpoints and one OUT endpoint, and `usb_msc` one of each. The STM32F446 and STM32F7 have 5 of each beside EP0, which fits two ports and the disks, as do the 7 of each of the nRF52840. The STM32F405 and F411 have 3, so a second port is rejected there with `USB IN eps >3` ([Errors](#errors)): one port and the disks fit (3 IN endpoints), and two ports need 4. The RP2350 has 15 of each, which fits two ports and the disks.

`stdout` can be loaded several times, so a log over UART continues in parallel. Each log starts with the configuration line after its own `mod` line.

A burst of messages can lose lines: up to 8 lines wait for a slow output, and further ones are dropped. The log then shows `... dropped <n> messages`. The lines of the load and the table of the tasks are not dropped there: they wait.

The baud rate has no effect. The log never stops the firmware:

| Terminal on the host                          | Log                                                                                                                                                |
| --------------------------------------------- | -------------------------------------------------------------------------------------------------------------------------------------------------- |
| Closed, cable disconnected, or host suspended | The newest 4 KiB are kept, and sent when a terminal opens. The first line can be incomplete                                                        |
| Open and reading                              | Sent immediately                                                                                                                                   |
| Open but not reading                          | Once 4 KiB are waiting, a line waits up to 100 ms and is then dropped. The following lines are dropped without waiting, until the host reads again |

A terminal is open while DTR is set. Linux sets DTR when a program opens the port. If a program disables hang-up on close (`stty -hupcl`), DTR remains set after it closes the port, and the terminal counts as open.

The USB vendor and product ID is 1209:0001, the test ID of [pid.codes](https://pid.codes/1209/0001/). It is for development only, and must not be used in a product.

The USB serial number, the `<id>` above, is the unique ID of the chip in uppercase hex digits, its 32-bit words from the last to the first: three words (24 digits) on the STM32, two (16 digits) on the nRF52840 and the RP2350.

## Disk over USB

`usb_msc` exports a disk on the USB connector of the chip (mass storage), available on STM32F4, STM32F7, nRF52840 and RP2350. On the host it appears as a USB disk, with vendor `NodeFlt` and product `nodeflight`. Its argument is the name of a registered disk: `int`, or the instance name of an `sdcard` module. The following lines export the internal disk and the SD card of an `sdcard` module named `ext`:

```
mod - usb_msc int
mod - usb_msc ext
```

Each line adds the disk as the next logical unit (LUN) of one USB mass storage interface, from LUN 0 in the order of the lines, up to 2 disks. A disk is exported once. The host reads the number of LUNs when it enumerates the device, so each line after the first disconnects the device; it connects again 200 ms after the last `usb_msc`, `usb_vcp` or `usb_vcp2` line.

A disk is read-only over USB when its status has write protection (`STA_PROTECT`); `int` always has it. With `usb_vcp` or `usb_vcp2` as well, the USB device has both the serial ports and the disks.

The host and the firmware never use a disk at the same time. The firmware has every disk at boot, and the host sees the USB disk without a medium, so it mounts nothing. NFCP `FILE EXPORT` hands a disk to the host ([NFCP specification](nfcp-specification.md), section 7.3); the host then sees a medium and may mount it, and NFCP `FILE` operations on the volume get `BUSY`. The disk returns to the firmware when the host ejects it, when the host unconfigures or suspends the USB device, at an unplug, and at a restart. Use the export for troubleshooting; configure the device through NFCP `FILE`.

A line with an unknown disk, a disk exported before, or a third disk stops the load with `Unknown disk <name>`, `Dup disk <name>` or `LUNs >2`, followed by `Cannot init usb_msc` ([Errors](#errors)).

## Boot sequence

1. NodeFlight mounts internal flash storage as `/int`
2. The configuration `/int/boot.nfnet` is loaded
3. A stage of `/int/boot.nfnet` configures and mounts an external storage, preferably as `/ext`, and starts
4. `/int/boot.nfnet` adds an external netlist as config source, preferrably `/ext/nf/main.nfnet` (the layout of the NodeFlight compiler), after its stage
5. `/ext/nf/main.nfnet` includes the application specific netlists needed

## Best practice

On board flash is not intended to be updated by the end user, but by the board developer. A common practice between board manufacturers and application developers needs to be established.

Therefore, the following convention is used for netlists:

### `/int/boot.nfnet`
Bare minimum for configuration of external flash and load `/ext/nf/main.nfnet`. May also start of necessary interfaces for system functionality, for example fan control, or possibly debug IO in a development environment. The log drops lines while no handler is registered, so a `stdout` module is best the first `mod` line of this file: configuration errors on the lines before it are not shown.

On a board that is updated over USB, the first stage holds USB with NFCP and the log only. The SD card and the rest follow in a later stage. A fault there, or in a file on the card, leaves the first stage running, and the next firmware still goes in over USB.

Example:
```
begin boot 0.1

# Setup SD card interface

per sdcard_cs gpio_a15 pin_a15
per sdcard_spi spi1 pin_a05 pin_a07 pin_a06 dma_none dma_none

mod ext sdcard sdcard_spi sdcard_cs

end boot

# Load external configuration

inc /ext/nf/main.nfnet
```

### `/int/defaults.nfnet`
Include `per` lines mapping peripherals to pins, without instancing. Should be possible to include to simplify loading of modules, without significant overhead, and without occupying resources, even though multiple `per` lines may use the same. No `mod` lines is allowed.

Those lines act as defaults, and can be overridden by application configuration: `per` lines store the template under its tag, and a later `per` line with the same tag replaces it, so an application file that comes after `inc /int/defaults.nfnet` redefines a default by repeating its tag. A stage of only comments and no lines loads.

`defaults.nfnet` holds only hardware that is soldered onto the board or is on the chip, such as an on-chip temperature sensor. Hardware that the user wires to the board, such as sensors on a breadboard, is application configuration on the card (`/ext/nf/sensors.nfnet`). The repository holds no card files: a lab setup changes, and its files stay with the lab.

Example:
```
begin defaults 0.1

# mpu6500 interface
per mpu6500_cs gpio_d04 pin_d04
per mpu6500_int gpio_c00 pin_c00
per mpu6500_spi spi2 pin_d03 pin_c03 pin_c02 dma_none dma_none

# uart2 full duplex
per uart2_full uart2 pin_d05 pin_d06 dma_1_6 dma_1_5

# uart2 half duplex
per uart2_half uart2 pin_none pin_d06 dma_1_6 dma_1_5

end defaults
```

### `/int/board.nfboard`
Metadata of the board for the GUI, KDL: name, vendor, target and the NFCP ports, log ports, disks, USB disks and chained file that `boot.nfnet` sets up. The firmware does not parse it, only serves it as a file of `/int`. The build compares it with `boot.nfnet` and the target of the deployment. Format and check: [Board metadata](board_metadata.md).

### `/ext/nf/main.nfnet`
Loader for application configuration. Intended to load necessary configuration, to opt-in or opt-out of using the defaults. To load files containing glue to connect hardware to control logic, and load control logic models. Intended to only contain `inc` statements. Each included file holds its stages, in the order of their criticality: a stage that fails leaves the stages of the files before running.

Example:
```
inc /int/defaults.nfnet
inc /ext/nf/control-loop.nfnet
inc /ext/nf/sensors.nfnet
inc /ext/nf/telemetry.nfnet
inc /ext/nf/glue.nfnet
```
