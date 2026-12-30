# Record format

A record `<name>.nfrec` holds samples of values with their number and time, so that a gap is visible. Three writers use the format: the [recorder](modules/recorder.md) of a device, the [simulation](simulation.md) and host tools.

```mermaid
flowchart LR
  H["Header<br>identity, period"] --- C["Channels<br>type and name"] --- S0["Sample 0"] --- S1["Sample 1"] --- S2["Sample 4"] --- X["Cut sample"]
  classDef head fill:#fff3c4,stroke:#b8962e
  classDef data fill:#eaf1fa,stroke:#7a9cc6
  classDef bad fill:#fbe3e3,stroke:#c06060
  class H,C head
  class S0,S1,S2 data
  class X bad
```

*A record after a loss of power. The numbers show that two samples are missing. The last sample is incomplete, and a reader ignores it.*

| Property                                      | Effect                                                                     |
| --------------------------------------------- | -------------------------------------------------------------------------- |
| Written front to back, no field known only at the end | A file cut after its header keeps every complete sample            |
| One schedule per file                         | Runs of different schedules have numbers and times of their own            |
| No checksum                                   | The file system or the transport protects the content; NFCP `FILE` has a CRC-32 per chunk |

`src/core/nfrec.h` implements the format for the firmware, `tools/nfrec.py` for the host.

## Layout

The samples follow the header up to the end of the file. Multi-byte fields are big-endian, as in the [NFCP specification](nfcp-specification.md). Offsets and sizes are in bytes. `f32` is an IEEE 754 binary32. A name is UTF-8 without a terminator and contains no 0x00.

### Header

| Offset | Size | Type        | Field             | Meaning                                                             |
| ------ | ---- | ----------- | ----------------- | ------------------------------------------------------------------- |
| 0      | 8    | `bytes[8]`  | magic             | `89 4e 46 52 45 43 0d 0a`: 0x89, `NFREC`, CR, LF                    |
| 8      | 2    | `u16`       | version           | Format version, 1                                                   |
| 10     | 2    | `u16`       | header size       | Offset of the first sample                                          |
| 12     | 1    | `u8`        | build ID length   | 0 to 20; 0 for a writer without a build ID                          |
| 13     | 20   | `bytes[20]` | build ID          | Build ID of the firmware, padded with 0x00                          |
| 33     | 32   | `bytes[32]` | config digest     | Digest of the loaded configuration; 0x00 without one                |
| 65     | 32   | `bytes[32]` | parameter digest  | Digest of the parameters at the start of the record; 0x00 without one |
| 97     | 4    | `f32`       | period            | Nominal period of the schedule in seconds, before decimation; 0 if unknown |
| 101    | 4    | `u32`       | decimation        | Runs of the schedule per sample, from 1                             |
| 105    | 1    | `u8`        | channel count     | n, 1 to 255                                                         |
| 106    | 1    | `u8`        | schedule length   | Bytes of the schedule name, 0 to 64                                 |
| 107    | s    | `str`       | schedule          | Name of the schedule; empty for samples of no schedule              |
| 107 + s |     |             | channels          | n channel entries                                                   |

The build ID and the digests are those of the [identity](identity.md) of the device.

A channel entry:

| Offset | Size | Type  | Field       | Meaning                                                              |
| ------ | ---- | ----- | ----------- | -------------------------------------------------------------------- |
| 0      | 1    | `u8`  | type        | Value type: 1 `float`, 2 `bool`, 3 `int` (section 8.1 of the NFCP specification) |
| 1      | 1    | `u8`  | name length | 1 to 64                                                              |
| 2      | m    | `str` | name        | Name of the channel, unique in the file                              |

A reader skips the bytes between the last channel entry and the offset in `header size`, so a later writer can add fields there. A change that an old reader cannot skip gets a new version, which the reader refuses.

### Sample

A sample has 8 + 4 × n bytes. Content and encoding are those of a sample of the NFCP `MONITOR FRAME` (section 7.4), with a number:

| Offset | Size  | Type       | Field   | Meaning                                                              |
| ------ | ----- | ---------- | ------- | -------------------------------------------------------------------- |
| 0      | 4     | `u32`      | number  | Counts every sample due, also a dropped one; wraps after 2^32 − 1    |
| 4      | 4     | `u32`      | time_us | Time since the previous sample in the file, µs; 0 for the first      |
| 8      | 4 × n | `value[n]` | values  | The channels in the order of their entries, 4 bytes each             |

| Value type | Encoding                        |
| ---------- | ------------------------------- |
| `float`    | `f32`                           |
| `bool`     | `u32`, 0 or 1                   |
| `int`      | `i32`, two's complement         |

| Number compared with the one before | Meaning                                                                       |
| ----------------------------------- | ----------------------------------------------------------------------------- |
| One higher                          | Consecutive samples                                                           |
| Higher by k                         | k − 1 samples are missing. The step, modulo 2^32, is 1 to 2^31 − 1             |

The time after a gap covers the missing samples, so the sum of the times is the time since the first sample.

## Reading

| Content                                                             | Result                                |
| ------------------------------------------------------------------- | ------------------------------------- |
| Bytes at the end that do not make up a full sample                  | Cut sample, ignored                   |
| End of the file within the header                                   | Not readable                          |
| Wrong magic, unknown version, field outside its set, number that does not step forward, time other than 0 on the first sample | Malformed |

The magic also detects a file that was transferred as text: its first byte is no ASCII character, and CR LF does not survive a conversion of line ends.

## Tool

`tools/nfrec.py` prints and converts records:

```sh
tools/nfrec.py info control.nfrec
tools/nfrec.py to-csv control.nfrec control.csv
tools/nfrec.py from-csv --type armed=bool input.csv input.nfrec
```

| Command    | Table                                                                                     |
| ---------- | ----------------------------------------------------------------------------------------- |
| `to-csv`   | One line per sample: number, time since the first sample in µs, channels                   |
| `from-csv` | Column `time_us`, an integer, or `time`, in seconds, then the channels. The first sample is at time 0 |

```
time,setpoint
0,0
0.1,1
1.5,-1
```

## Example

The schedule `fast` at 8 kHz, every second run, with the channels `gyro.x` (float), `armed` (bool) and `n` (int). Two samples: number 0 with 1.5, true and −7, and number 3, 751 µs later, with −0.5, false and 8. Two samples are missing between them. The digests are `c0 ... c0` and `d0 ... d0`. The header has 129 bytes, a sample 20.

```
89 4e 46 52 45 43 0d 0a 00 01 00 81 14 10 11 12
13 14 15 16 17 18 19 1a 1b 1c 1d 1e 1f 20 21 22
23 c0 c0 c0 c0 c0 c0 c0 c0 c0 c0 c0 c0 c0 c0 c0
c0 c0 c0 c0 c0 c0 c0 c0 c0 c0 c0 c0 c0 c0 c0 c0
c0 d0 d0 d0 d0 d0 d0 d0 d0 d0 d0 d0 d0 d0 d0 d0
d0 d0 d0 d0 d0 d0 d0 d0 d0 d0 d0 d0 d0 d0 d0 d0
d0 39 03 12 6f 00 00 00 02 03 04 66 61 73 74 01
06 67 79 72 6f 2e 78 02 05 61 72 6d 65 64 03 01
6e 00 00 00 00 00 00 00 00 3f c0 00 00 00 00 00
01 ff ff ff f9 00 00 00 03 00 00 02 ef bf 00 00
00 00 00 00 00 00 00 00 08
```
