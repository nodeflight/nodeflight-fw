# Record format

A record, a file `<name>.nfrec`, holds samples of values: the values that a `recorder` module writes to a disk of the device ([Recorders](configuration.md#recorders)), the values that a simulation reads and writes ([Simulation](simulation.md)), and values that host tools produce. Every sample has its number and its time, so a gap in the samples is visible.

One file holds the samples of one schedule. The runs of different schedules have numbers and times of their own, so a writer with several schedules writes a file for each.

A record is written front to back, without seeking and without a field that is known only at the end. A file that is cut at any position after its header, by a loss of power or a full disk, keeps every complete sample readable.

`src/core/nfrec.h` implements the format for the firmware, `tools/nfrec.py` for the host.

## Layout

The header is followed by the samples up to the end of the file. Multi-byte fields are big-endian, as in the [NFCP specification](nfcp-specification.md). Offsets and sizes are in bytes. `f32` is an IEEE 754 binary32. A name is UTF-8 without a terminator and contains no 0x00.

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

The header size is that of version 1 plus any bytes between the last channel entry and the first sample. A reader skips such bytes, so a later writer can add fields there without a new version. A change that an old reader cannot skip gets a new version, which the reader refuses.

### Sample

A sample has 8 + 4 × n bytes, with the content and encoding of a sample of the NFCP `MONITOR FRAME` (section 7.4), and with its number:

| Offset | Size  | Type       | Field   | Meaning                                                              |
| ------ | ----- | ---------- | ------- | -------------------------------------------------------------------- |
| 0      | 4     | `u32`      | number  | Counts every sample due, also a dropped one; wraps after 2^32 − 1    |
| 4      | 4     | `u32`      | time_us | Time since the previous sample in the file, µs; 0 for the first      |
| 8      | 4 × n | `value[n]` | values  | The channels in the order of their entries, 4 bytes each             |

A `float` is an `f32`, a `bool` the `u32` 0 or 1, and an `int` an `i32` in two's complement.

- Consecutive numbers mean consecutive samples. A larger step is a gap; its size is the count of the missing samples. The step, modulo 2^32, is 1 to 2^31 − 1.
- The time after a gap covers the missing samples, so the sum of the times is the time since the first sample.

## Reading

- Bytes at the end of the file that do not make up a full sample are a sample that was cut, and are ignored.
- A file that ends within its header is not readable.
- A wrong magic, an unknown version, a field outside its set, a number that does not step forward, and a time other than 0 on the first sample make a file malformed.

The first byte of the magic is no ASCII character, and the CR LF does not survive a conversion of line ends, so the magic also detects a file that was transferred as text.

The format has no checksum: a cut end is the damage that a writer causes itself, and the file system or the transport protects the rest (NFCP `FILE` has a CRC-32 per chunk).

## Tool

`tools/nfrec.py` prints and converts records:

```sh
tools/nfrec.py info control.nfrec
tools/nfrec.py to-csv control.nfrec control.csv
tools/nfrec.py from-csv --type armed=bool input.csv input.nfrec
```

The table has a line per sample. `to-csv` writes the number, the time since the first sample in µs, and the channels. `from-csv` takes the time as the column `time_us`, an integer, or as `time`, in seconds; the first sample is at time 0:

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
