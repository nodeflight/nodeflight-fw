# Host, log and disks

These modules connect a device to a computer: NFCP for control and live values, the log, and disks.

| Function | Module | Connection |
| -------- | ------ | ---------- |
| [Host protocol](../system/host_access.md) | `nfcp` | Serial port or USB port |
| [Live values](#monitors) | `monitor` | Through `nfcp` |
| [Log](#log-over-usb) | `stdout` | Serial port or USB port |
| [USB disk](#disk-over-usb) | `usb_msc` | USB |
| SD card | `sdcard` | SPI |
| [Fault report](recorder.md#fault-report) | `fault_report` | File on an SD card |

## Monitors

A `monitor` line reserves the memory for a stream of values to a host. The host selects the schedule and the values during operation.

```
mod mon_fast monitor 16 8192
mod mon_slow monitor 4 1024
```

The arguments are the number of channels, 1 to 29, and the buffer size in bytes. One monitor streams one schedule at a time. Two schedules at once need two monitors.

| Memory | Bytes |
| ------ | ----- |
| Buffer | `buffer` |
| Channels | 8 per channel |
| Task | About 1400 |

| Buffer | Size |
| ------ | ---- |
| One sample of n values | 8 + 4 × n bytes |
| Smallest buffer | 32 samples of all channels: 384 bytes for 1 channel, 768 for 4, 2304 for 16, 3968 for 29 |
| 8192 bytes, 4 values at 8 kHz | 340 samples, 42 ms |

A sample that finds the buffer full is dropped, and the host sees the gap. An idle monitor takes no execution time.

## USB functions

One USB connector carries up to two serial ports and two disks. STM32F4, STM32F7, nRF52840 and RP2350 have it.

```
var nfcp_lock bool false
per ser_usb usb_vcp
mod - nfcp ser_usb @nfcp_lock
per usb_log usb_vcp2
mod - stdout usb_log
```

| Function | IN endpoints | OUT endpoints | Interfaces |
| -------- | ------------ | ------------- | ---------- |
| Serial port `usb_vcp`, `usb_vcp2`, each | 2 | 1 | 2 |
| Disks `usb_msc`, together | 1 | 1 | 1 |

| Chip | Endpoints in each direction | Possible functions |
| ---- | --------------------------- | ------------------ |
| STM32F405, F411 | 3 | One port and the disks |
| STM32F446, STM32F7 | 5 | Two ports and the disks |
| nRF52840 | 7 | Two ports and the disks |
| RP2350 | 15 | Two ports and the disks |

The order of the lines sets the interface numbers. The first port appears on Linux as `/dev/serial/by-id/usb-NodeFlight_<target>_<id>-if00`, the second as `-if02`, and disks after both as `-if04`. The interface name stays with the peripheral: `NodeFlight port 1` for `usb_vcp`, `NodeFlight port 2` for `usb_vcp2`.

- `<id>` is the unique ID of the chip.
- The STM32 uses `pin_a11` and `pin_a12`. The other chips have dedicated pins.
- The USB ID 1209:0001 is a test ID of [pid.codes](https://pid.codes/1209/0001/), **for development only and not for a product**.

## Log over USB

The log never stops the firmware:

| Terminal on the host | Log |
| -------------------- | --- |
| Closed, cable disconnected, or host suspended | The newest 4 KiB wait for the next terminal. The first line can be incomplete |
| Open and reading | Sent immediately |
| Open but not reading | After 4 KiB, a line waits up to 100 ms and is dropped. Later lines are dropped at once until the host reads again |

- Several `stdout` lines give several logs, such as on USB and on a serial port. Each log starts after its own line.
- Up to 8 lines wait for a slow output. Further ones are dropped, and the log shows `... dropped <n> messages`. Load messages and the task table wait and are not dropped.
- The baud rate has no effect. A terminal counts as open while DTR is set. Linux sets it when a program opens the port, and keeps it after closing with `stty -hupcl`.

## Disk over USB

`usb_msc` shows a disk on the host. The argument is `int` or the name of an `sdcard` module:

```
mod - usb_msc int
mod - usb_msc ext
```

| Property | Value |
| -------- | ----- |
| Number of disks | 2, each exported once |
| Order | Order of the lines, from LUN 0 |
| Write protection | Always for `int` |
| Start of an export | Request over NFCP, see [Volume access](../system/storage.md#volume-access) |
| End of an export | Eject on the host, or a suspend of the USB device |

Each additional USB line reconnects the device, 200 ms after the last one. The export serves troubleshooting. Configuration files belong on the device through NFCP.

## Modules

<!-- moddoc: chapters sdcard -->

<!-- moddoc: chapters stdout -->

<!-- moddoc: chapters nfcp -->

<!-- moddoc: chapters usb -->
