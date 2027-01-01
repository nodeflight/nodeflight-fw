# Load errors

How a device reports an error in its [configuration](configuration.md), and what each message means. [Configuration and start](system/startup.md#load-errors) describes the concept.

## Stop of the load

Loading stops at the first rejected line, or at the `end` of a stage with an [error that shows only there](#link-errors). Both name the line with the error:

| Part | After the stop |
| ---- | -------------- |
| Stages started before | Keep running |
| Stage of the line | Does not start. Its modules stay created, its links stay unconnected, and its schedules never run |
| Tasks of modules loaded before the line, such as the log, USB and the SD card | Keep running |

The log names file, line and reason, followed by the identity and the [load status](identity.md#load-status):

```
[config error]: /int/boot.nfnet:5: Args 3, need 4
reset: power-on
version: 0.1
build: 00873237713c1a90 27393be28749ea84d527971958a15952dc4fb90d
config: 0f3c...
load: stop /int/boot.nfnet:5: Args 3, need 4
```

## Result of a stop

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

## Lines in the log

A rejected `mod` line can log a second `[config error]` line, `Cannot init <type>`, after the one with the cause. The load status has the first one:

```
[config error]: /int/boot.nfnet:7: Dup source rx
[config error]: /int/boot.nfnet:7: Cannot init fport
...
load: stop /int/boot.nfnet:7: Dup source rx
```

Lines of a driver or a module before the `[config error]` line can give details.

**The log shows lines only after a `stdout` module has loaded**, so this module belongs at the start of the first stage. The [native target](install.md#native-target) shows all lines on its standard output.

## Messages

The tables group the messages by area. A name in front of a meaning is the instruction, module type or peripheral that reports it.

### Files and stages

| Message | Meaning |
| ------- | ------- |
| `Cannot open, error <n>` | File cannot be opened; `<n>` is a [file error](#file-errors). Reported as line 0 |
| `Cannot read` | Read error in the file |
| `Watchdog reset` | The [watchdog](system/safety.md#watchdog) has reset the device, which loads nothing until a power cycle or a reset by the pin. Reported as line 0 of `/int/boot.nfnet`, on a board visible to a debugger only, since no log port is open |
| `Out of memory: <n> B, left <m> B` | The line needs a block of `<n>` bytes, `<m>` bytes are left |
| `Kernel objects ><n>` | The line needs a lock or queue, and all `<n>` that the firmware can hold are in use |
| `Line >509B` | Line longer than 509 bytes |
| `NUL byte` | The line has a byte 0x00 |
| `Words >32` | Line of more than 32 words, also a comment |
| `Unknown instr <word>` | First word is not an instruction. A tab belongs to the word |
| `Args <n>, need <m>` | `<n>` words after the instruction, `<m>` required |
| `Not in stage` | `per`, `mod`, `sch`, `var` or `end` outside of a stage |
| `Inc in stage` | `inc` inside a stage |
| `Begin in stage` | `begin` inside a stage; stages do not nest |
| `Bad stage name` | `begin`: name not 1 to 31 bytes of printable ASCII (0x21 to 0x7e) |
| `Bad version <v>` | `begin`: version not of the form `<major>.<minor>`, two decimal integers. Also with a correct version, if the lines end with CR LF |
| `Version <v>, need <f>` | `begin`: version `<v>` not supported by the firmware of version `<f>` |
| `Dup stage <name>` | `begin`: stage `<name>` begun before in the load |
| `End <name>, open <b>` | `end`: the open stage is `<b>` |
| `No end <name>` | The file ends inside stage `<name>`. Reported at its `begin` line |
| `Bad int <word>` | Not a decimal integer from -2147483647 to 2147483647 |
| `Bad float <word>` | Not a decimal number, or beyond the range of `float` |
| `Bad bool <word>` | Neither `true` nor `false` |
| `Inc queue full` | `inc`: 15 files wait in the queue |

### Peripherals and resources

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
| `Need both dma or none` | `mod`: STM32, RP2350: the `per` line of an `spi` has only one of its two DMA resources |
| `Baud rate too low` | `mod`: the `spi` has no clock as slow as the module needs |
| `Cannot configure serial port` | `crsf`, `fport`: the [serial port](peripherals.md#serial-ports) refuses the settings. A line before it in the log gives the reason |
| `Socket path in use` | `host_socket`: a process listens on the path, or the file is not a socket |
| `Socket path >107B` | `host_socket`: path longer than 107 bytes |
| `Socket error <n>` | `host_socket`: the system refused the socket; `<n>` is `errno` |

### Schedules, timers and parameters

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
| `PWM: need pin, DMA, same rate` | `dshot`: the output refuses the frames. Its `per` line lacks the pin or the DMA, or another channel of the timer has another rate |
| `PWM: need capture, pin, DMA, same rate` | `dshot_bidir`: as above, or the output cannot receive |
| `Every <n>, min 1` | `print_f`: `every` below 1 |
| `Bad var name` | `var`: name not 1 to 64 bytes of printable ASCII (0x21 to 0x7e) |
| `Dup var <name>` | `var`: parameter `<name>` defined before |
| `Vars >65535` | `var`: 65535 parameters defined before |
| `Range <value>` | `var`: `<value>` outside `<min>` to `<max>`, or `<min>` greater than `<max>` |

### Disks and USB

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

### Module arguments

| Message | Meaning |
| ------- | ------- |
| `Unknown type <type>` | `mod`: no module type `<type>`; `var`: no parameter type `<type>` |
| `Bad <word>, need > 0` | `der_f` and the [filters](filters.md): `cutoff`, `frequency`, `width` or `min` is 0, negative or not finite |
| `Channels <n>, 1<=x<=29` | `monitor`: number of channels out of range |
| `Bad max_age, 0.001<=x<=60` | `heartbeat_monitor`: `max_age` in seconds out of range |
| `Bad wrap range` | `int_wrap_f`: `max` is not above `min`, or the range is not finite |
| `Empty input range` | `map_f`: `in_min` equals `in_max` |
| `Hysteresis <0` | `threshold_f`: `hysteresis` is negative or not a number |
| `Pull <word>, need none, up, down` | `gpio_in`: unknown word for `pull` |
| `Rate <n>, need 300 or 600` | `dshot`, `dshot_bidir`: unknown frame rate |
| `Pole pairs <n>, need 1 or more` | `dshot_bidir`: pole pairs below 1 |
| `Frequency <n>, need >=1` | `crsf`: frequency below 1 |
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

### Link errors

| Moment | Checked | Load status |
| ------ | ------- | ----------- |
| `mod` line | Link names, parameters and sources | `load: stop <file>:<line>: <reason>`, with the `mod` line |
| `end` of the stage | All links of the stage. The log names each failed one | As above, with the `mod` line of the first failed link |
| `end` of the stage, after the links | A source for each schedule | `load: stop <file>:<line>: No period <name>`, with the `sch` line |
| `end` of the stage, after the links | Frequencies of [filters](filters.md#limits) | `load: stop <file>:<line>: Cutoff too high, sch <name>`, with the `mod` line of the filter |

The stage does not start. After a started stage, the status reads `load: degraded, stop ...`.

| Message                      | Meaning                                               |
| ---------------------------- | ----------------------------------------------------- |
| `Bad name <name>`            | Link name not of the form `<module>.<output>`         |
| `Dup source <name>`          | An instance `<name>` with outputs exists already      |
| `Unknown <module>.<output>`  | No instance `<module>`, or no output `<output>` of it |
| `Bad type <module>.<output>` | Output type differs from the type of the argument, or the size of a vector |
| `Unknown @<name>`            | No `var` line `<name>` before the `mod` line          |
| `Bad type @<name>`           | Parameter type differs from the type of the argument  |

## File errors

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
