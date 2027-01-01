# Recorder

A recorder writes samples of a schedule to a disk, without a host. [Observation](../system/observation.md) compares it with the log and the monitor.

```
mod rec recorder fast ext 4 49152 1 @rec_run
mod - rec_f rec imu.gyro_x
mod - rec_f rec sum.out
mod - rec_b rec armed.out
```

The channel lines `rec_f`, `rec_b` and `rec_i` follow the recorder in the same stage. A channel has the name of its link, at most 64 bytes, once per recorder.

## Recording of a flight

For a flight, `run` follows the [arming gate](arming.md#arming-gate), so each flight gives a file without a host. This example goes into the stage of the gate. It records the sticks at 100 Hz and the gyro at 2 kHz, from the arming until 2 s after the disarming:

```
var rec_after float 2
var rec_down float -1
var rec_end float 0
mod armed arming_to_bool radio gate.out
mod rec_left int_limit_f radio @rec_down armed.out @rec_after @rec_end @rec_after
mod rec_run threshold_f radio rec_left.out 0.005 0

mod sticks recorder radio ext 5 2048 1 rec_run.out
mod - rec_f sticks rc.ch1
mod - rec_f sticks rc.ch2
mod - rec_f sticks rc.ch3
mod - rec_f sticks rc.ch4
mod - rec_b sticks armed.out

mod tuning recorder fast ext 3 49152 4 rec_run.out
mod - rec_f tuning imu.gyro_x
mod - rec_f tuning imu.gyro_y
mod - rec_f tuning imu.gyro_z
```

| Line | Effect |
| ---- | ------ |
| `armed` | A permit is no value to record and no `run`, so `arming_to_bool` shows it |
| `rec_left` | Seconds that the recording goes on: 2 while armed, then down to 0. It is 0 after the start, so nothing is recorded before the first arming |
| `rec_run` | True while time is left. The level of 0.005 s is half a period of `radio` |
| `sticks`, `tuning` | Two recorders can run at once, and start with the same arming. `tuning` takes every 4th run of a schedule at 8 kHz |

- A disarming for less than 2 s does not end the file: both flights are in one.
- Nothing from before the arming is recorded. For more, `run` can follow the arm switch instead of the permit.
- Signals to compare with each other belong in one recorder: two files have no common time.
- The recorders only read the permit. An error of the disk or a full buffer has no effect on the arming.

## Recording control

The recorder reads `run` once per run of its schedule, after all modules. The place of its line does not matter. The schedule can belong to an earlier stage.

| `run` | Effect |
| ----- | ------ |
| Changes to true | A new file starts with the sample of this run |
| Changes to false | The sample of the previous run is the last one |
| True for a single run | A file with one sample |
| True again while the last file closes | The next file starts after that. Each sample missed until then counts for the [fault](../configuration.md#faults) `recorder.lost`. A shorter true gives no file, and counts as well |
| True before the end of the load | The recording starts at the end of the load |
| `-` | Recording from the end of the load on, without an end |

The log shows each finished file, and how close the disk came to a loss of samples:

```
recorded /ext/rec/00007.nfrec: 80000 samples, 0 dropped
recorder tuning: buffer 31 %, write 48 ms
```

| Value | Meaning |
| ----- | ------- |
| `samples` | In the file |
| `dropped` | Found the buffer full |
| `buffer` | Highest fill of the buffer. At 100 %, samples can be missing |
| `write` | Longest time of a write with the sync that follows it, or of the creation of the file |

## Files

Each recording is a file `/<disk>/rec/<number>.nfrec` in the [record format](../record_format.md).

| Property | Value |
| -------- | ----- |
| Number | 5 digits, one above the highest in the directory. The order of the numbers is the order of the recordings |
| Largest file | 4 GiB, limit of the FAT file system |
| File time | Not useful: the firmware has no calendar |
| Loss of power or reset | The file misses about the last second, or more with a slow disk |
| USB export during a recording | `BUSY` until the file is closed |
| NFCP access during a recording | Reading is possible. Remove, rename and write give `BUSY` for this file |

Conversion on the host:

```sh
tools/nfrec.py info 00001.nfrec
tools/nfrec.py to-csv 00001.nfrec 00001.csv
```

## Buffer size

The buffer holds the samples while the disk is busy:

    buffer = (8 + 4 × channels) × rate / decimation × delay

| Disk | Delay |
| ---- | ----- |
| SD card, by specification | Up to 250 ms |
| SDXC card, by specification | Up to 500 ms |
| SDHC card of 2015, measured at 192 kB/s | Up to 1.4 s, about every 20 s |

Up to 2048 bytes, and at most an eighth of the buffer, can already wait when a write starts.

| Example at 8 kHz, 4 channels, 250 ms | Buffer |
| ------------------------------------ | ------ |
| Every run | 48000 bytes |
| Every 4th run | 12000 bytes |

A sample that finds the buffer full is dropped, and the recording goes on:

| Where | What shows the loss |
| ----- | ------------------- |
| Log and [fault report](#fault-report), during the recording | The [fault](../runtime_log.md#faults) `recorder.lost` with the name of the recorder and the number of dropped samples |
| File | A gap in the sample numbers. Later times stay correct |
| Log, once the file is closed | The number of dropped samples. Missing after a loss of power or an error |

**The SPI of the card needs both DMA streams.** Without DMA, an interrupt per byte delays every schedule: on the NUCLEO-F722ZE, a schedule at 8 kHz lost 7 % of its runs during a recording, and none with DMA. The sample times show lost runs, the sample numbers do not.

| Memory | Bytes |
| ------ | ----- |
| Buffer | `buffer` |
| Channels | 12 per channel, and twice the name of each used one |
| Task and write block | About 19800, and 4 per channel above 14 |

## Recording errors

An error ends the recording. A new recording starts at the next change of `run` to true, or after a restart with `-`.

| Message | Cause |
| ------- | ----- |
| `[recorder error]: Disk exported <disk>` | The USB host has the disk at the start |
| `[recorder error]: Disk full <file>` | No space, or a file of 4 GiB. The file keeps the samples that fit |
| `[recorder error]: No number left <directory>` | `99999.nfrec` exists |
| `[recorder error]: Cannot write <file>, error <n>` | [File error](../load_errors.md#file-errors) `<n>`: 12 for a failed write, 10 for a missing card, 11 for a card removed between two writes |
| `[recorder error]: No channels <name>` | No channel line. The recorder never records |

## Fault report

`fault_report` keeps the [faults](../runtime_log.md#faults) of each start in a text file. The supplied board configurations have its line directly after the `sdcard` line:

```
mod ext sdcard sdcard_spi sdcard_cs
mod - fault_report ext
```

A report, `/ext/fault/00042.txt`:

```
reset: power-on
version: 0.1
build: 1f0c5a7be2d94c60 a5675f6
config: 5b0f...
load: complete
0:00:10.112 start
0:02:41.900 serial.lost usart3 x1
0:02:51.904 serial.lost usart3 x412
```

| Property | Value |
| -------- | ----- |
| Number | 5 digits, one above the highest in the directory |
| `start` | The first line, up to about 10 s after the load, also without faults |
| Line | A new fault at once, then one every 10 s while it goes on, with the number of times since the last line |
| Time | Of the line, since the start of the device. It starts again from 0 after [49.7 days](../system/time.md#two-clocks). A fault from before the `start` line is later in the file than it occurred |
| Loss of power | Misses only the occurrences since the last line |
| Missing or full card, USB export | Nothing waits for the card. The lines come up to 10 s after it is available again, with all occurrences until then |
| Hard fault of the firmware | Not in the file. The report of the next start shows the cause of the reset |

The files stay on the card until a host removes them. A configuration has one `fault_report` at most.

**The SPI of the card needs both DMA streams**, as for the [recorder](#buffer-size). Without DMA, a write can itself delay fast schedules, which then have the fault `sch.lost`.

## Modules

<!-- moddoc: chapters record -->
