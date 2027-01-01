# NodeFlight configuration

The netlist is the text file that tells a device which modules to run. This page defines its language: lines, instructions, names and values. [Configuration and start](system/startup.md) describes the concept, the boot sequence and the split between board and application.

| Subject | Page |
| ------- | ---- |
| <a id="errors"></a><a id="file-errors"></a>Error messages of the load | [Load errors](load_errors.md) |
| <a id="resource-slots"></a>Resources, names and limits of each chip | [Peripherals of the chips](peripherals.md) |
| <a id="schedule-timing"></a><a id="faults"></a>Timing table and faults of a running device | [Timing and faults in the log](runtime_log.md) |
| Arguments and outputs of each module | [Modules](module_descriptions.md) |

<a id="configuration-files"></a>
## Netlist

A netlist has the suffix `.nfnet`. The device loads `/int/boot.nfnet` first, and the files that [`inc`](#inc) lines name after it. This one sends the log to `uart3`:

```
begin boot 0.1
per uart_st uart3 pin_d08 pin_d09 dma_1_3 dma_none
mod - stdout uart_st
end boot
```

### Lines and words

Each line holds one instruction: its name, then its arguments by position.

| Rule | Value |
| ---- | ----- |
| Separator of words | One or more spaces. A tab is no separator, and belongs to the word |
| Words of a line | At most 32 |
| Length of a line | At most 509 bytes, without the newline |
| End of a line | LF. With CR LF, as from some editors on Windows, the CR belongs to the last word and the load stops, such as with `Bad version 0.1` |
| Quotes | `"` encloses spaces and is dropped, as in a shell: `key="a b"` gives the word `key=a b`. Without a closing quote, it runs to the end of the line |
| Comment | A line whose first word starts with `#`. The limits of words and length apply to it too. A `#` later in a line starts no comment |
| Empty line | Permitted everywhere |
| Byte 0x00 | Not permitted |

### Numbers and truth values

`var` lines and constant arguments of `mod` lines use the same forms:

| Type | Form | Range |
| ---- | ---- | ----- |
| `int` | Optional `-`, digits | -2147483647 to 2147483647 |
| `float` | Optional `-`, digits, optional `.`: `-1.25`, `.5` and `3.`, but not `1e3` or `+1` | Up to about 3.4e38, rounded to the nearest `float` |
| `bool` | `true` or `false` | |

## Instructions

| Instruction | Effect | Place |
| ----------- | ------ | ----- |
| [`begin`](#begin-and-end) | Opens a stage | Outside of a stage |
| [`end`](#begin-and-end) | Closes the open stage and starts it | In a stage |
| [`per`](#per) | Defines a template for a peripheral | In a stage |
| [`sch`](#sch) | Defines a schedule | In a stage |
| [`var`](#var) | Defines a parameter | In a stage |
| [`mod`](#mod) | Creates a module instance | In a stage |
| [`inc`](#inc) | Loads another netlist afterwards | Outside of a stage |

A line has exactly the declared arguments.

<a id="stages"></a>
### `begin` and `end`

```
begin <name> <major>.<minor>
end <name>
```

A stage is a group of lines that starts as a unit. [Stages](system/startup.md#stages) describes start and failure.

| Argument | Rule |
| -------- | ---- |
| `<name>` | 1 to 31 bytes of printable ASCII (0x21 to 0x7e), unique within the load. The same word at `begin` and `end` |
| `<major>.<minor>` | Version of nodeflight-fw that the stage is written for. The major equals that of the firmware, the minor is at most that of the firmware |

The firmware is version 0.1 (`src/core/version.h`). The syntax may change in any version until the first release.

| Property | Rule |
| -------- | ---- |
| File | A stage begins and ends in one file |
| Nesting | Not possible |
| File cut short inside a stage | The `end` is missing, so the stage does not start |
| File cut short between two stages, or before an `inc` line | Loads as complete |

A first stage with the log, the SD card and the fault report keeps them running when the application on the card fails:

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

### `per`

```
per <tag> <peripheral> <resource>...
```

| Argument | Rule |
| -------- | ---- |
| `<tag>` | Name of the template, for the `mod` lines |
| `<peripheral>` | [Peripheral](peripherals.md#peripheral-names) of the chip, such as `uart3` |
| `<resource>` | One for each [slot](peripherals.md#resource-slots) of the peripheral type, in the order of the slots. `pin_none` or `dma_none` for an unused one |

- A `per` line is only a template and occupies nothing. The `mod` line that names it creates the interface and claims the resources.
- Several templates can name the same peripheral or resource.
- A later line with the same tag replaces the template.

A board file can therefore offer defaults, and an application selects or replaces them.

### `sch`

```
sch <name> <priority>
```

| Argument | Rule |
| -------- | ---- |
| `<name>` | Unique within the load |
| `<priority>` | 0 to 7, within the [band of the schedules](system/scheduling.md#priority-bands). A higher number runs first |

- A schedule needs one source by the `end` of its stage: a module that triggers it, such as `sch_timer` or a motion sensor.
- A module runs only in a schedule of its own stage. Two modules take one of an earlier stage too: `sch_decim` to follow it, and `recorder` to sample it.

<a id="parameters"></a>
### `var`

```
var <name> <type> <value> [<min> <max>]
```

A parameter is a named value that modules read like a link, and that can change at run time.

| Argument | Rule |
| -------- | ---- |
| `<name>` | 1 to 64 bytes of printable ASCII (0x21 to 0x7e), unique within the load |
| `<type>` | `float`, `int` or `bool` |
| `<value>` | Value after each start, in the [form](#numbers-and-truth-values) of the type |
| `<min> <max>` | For `float` and `int`, both or neither. Without them, the limits of the type. `<value>` is inside |

```
var roll_kp float 0.42 0 2
mod roll_p mul_f fast roll_err.out @roll_kp
```

`@<name>` takes the place of a link in an argument of the same type. The `var` line comes before its first use, in the same or an earlier stage.

| Change at run time | Rule |
| ------------------ | ---- |
| By | NFCP `PARAM`, with a check of type and range ([NFCP specification](nfcp-specification.md#76-param-class-5)) |
| Before the end of the load | NFCP answers `BUSY`. Started stages read the initial values |
| Effect | At the next read by a module. A value is one word, written without synchronization with the schedules |

### `mod`

```
mod <name> <type> <argument>...
```

| Argument | Rule |
| -------- | ---- |
| `<name>` | [Instance name](#instance-names), or `-` for an unnamed instance |
| `<type>` | Module type, see [Modules](module_descriptions.md) |
| `<argument>` | In the order of the module description. `-` leaves out an optional one. A list, the last argument of some modules, takes all remaining words |

[Chapter layout](module_descriptions.md#chapter-layout) lists what an argument takes, such as the tag of a `per` line or a link.

### `inc`

```
inc <file>
```

| Property | Rule |
| -------- | ---- |
| `<file>` | Complete path, such as `/ext/nf/main.nfnet` |
| Order | The file loads after the present one ends. Several files load in the order of their lines |
| Waiting files | At most 15 |

## Links

A link connects an output to an argument by its name, `<module>.<output>`: the [instance name](#instance-names) and an output of the module type.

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
| Instance named `-` | Not possible, its outputs have no name |

A list, such as the inputs of `add_f`, has room for 28 links on a line.

## Instance names

An instance name is one word. The firmware does not check its characters. `/` separates levels by convention, such as `ctrl/roll/kp`.

| Character or name | Effect |
| ----------------- | ------ |
| Printable ASCII (0x21 to 0x7e) | Recommended |
| `.` in the name | The outputs are unreachable: a link name splits at its first `.` |
| Leading `@` | A link name reads as a parameter |
| `-` alone | Unnamed instance |
| Name of an earlier instance | The load stops if both have outputs |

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

## Recommended files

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
per uart2_full uart2 pin_d05 pin_d06 dma_1_6 dma_none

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
