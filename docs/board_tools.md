# Tools for a connected board

Python programs in `tools/` that talk to a running device over [NFCP](nfcp-specification.md), on its USB port or a UART.

| Program | Purpose |
| ------- | ------- |
| [`nfcp_check.py`](#board-check) | Compares a board with its deployment |
| [`nfcp_check.py --monitor`](#monitor) | Measures a stream of values |
| [`nfcp_put.py`](#file-transfer) | Writes one file to the device |

`<port>` in the examples is the port of the board, such as `/dev/serial/by-id/usb-NodeFlight_nodeflight-stm32f722xe_*-if00`.

## Board check

```
python3 -I tools/nfcp_check.py --port <port> --deployment deployments/nucleo-f722ze
```

It prints `ok` or `FAIL` per check, and exits with 1 on a failure. The checks are:

- The identity, the [config digest](identity.md#config-digest), the files of `/int` and the parameters, compared with the deployment
- A change of the parameter `test_kp`, and back
- A repeated request that opens a session
- A stream from the first monitor, if the deployment has a `monitor` line
- A simulation of 1 s, if it has a `sch_sim` line

| Option | Effect |
| ------ | ------ |
| `--port <port>` | Serial port, or the Unix socket of a process of the [native target](native_target.md) |
| `--baud <rate>` | Baud rate, for a serial adapter on a UART of the device |
| `--deployment <dir>` | Deployment on the board |
| `--ext <dir>` | Local copy of the files of the [card](#files-on-the-card) |
| `--ext-write` | Writes a file of 20 KB below `/ext/nfcheck/` on the card, reads it back, and repeats `MKDIR`, `RENAME` and `REMOVE` requests there |
| `--reset` | Restarts the device at the end, and waits for the port. With `--baud`, the port stays |
| `--selftest` | Checks the tool itself against the examples of the [NFCP specification](nfcp-specification.md), without a device |

**Requirements:** the deployment holds `var test_kp` and an unblocked `nfcp_lock`, as `nucleo-*`, `nrf52840-dk` and `native-sim` do. The tool needs `mtools` and the built `out/<name>/l1conf.img`.

### Files on the card

`--ext <dir>` maps `/ext/<path>` to `<dir>/<path>`. Each file below `<dir>` is compared with the card by its CRC-32:

```
python3 -I tools/nfcp_check.py --port <port> --deployment deployments/nucleo-f722ze --ext <card-dir>
```

| Files | Expected state of a deployment that includes `/ext/nf/main.nfnet` |
| ----- | ------------------------------------------------------------------ |
| All are in `<dir>` | Complete load |
| No `--ext`, or a file is missing in `<dir>` | Stop outside a stage at that file, line 0 (load state 2), as with a card without its configuration |

## Monitor

`--monitor <schedule>[/<n>] <output>...` streams outputs from a free monitor, in place of the checks. It needs no `--deployment`:

```
python3 -I tools/nfcp_check.py --port <port> --monitor fast gyro.gyro_x gyro.gyro_y @test_kp
```

| Argument | Meaning |
| -------- | ------- |
| `<schedule>/<n>` | Samples every n-th run of the schedule |
| `<output>` | `<instance>.<output>`, or `@<var>` |
| `--seconds <s>` | Duration, 5 by default |

The report has the rates of frames, samples and bytes, the mean and the largest time between samples, and the samples lost in the device and on the link.

## File transfer

`nfcp_put.py` writes one local file to the device and verifies it by its CRC-32. It creates missing directories:

```
python3 -I tools/nfcp_put.py --port <port> <card-dir>/nf/main.nfnet /ext/nf/main.nfnet
```

The device loads the file at its next start. `nfcp_check.py --reset` restarts it.
