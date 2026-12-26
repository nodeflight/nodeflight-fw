# NodeFlight board metadata

`/int/board.nfboard` identifies the board to the GUI and describes how
`boot.nfnet` sets up NFCP, USB and the SD card for chain loading. The firmware
never parses the file: it serves it as a file of `/int`, over NFCP FILE and
over USB mass storage. The tool `tools/board_check.py` and the build compare
it with `boot.nfnet` and the target of the deployment, see
[Checking](#checking). The [catalog](catalog.md) of the deployment holds a copy.

The file is KDL v2, in the subset that `builddef/lib/kdl.py` parses (see
[KDL subset](module_description_format.md#kdl-subset)). The first node names the
format and its version.

```kdl
// Board metadata of the NUCLEO-F722ZE test bed, see docs/board_metadata.md
nodeflight-board version=1
name "NUCLEO-F722ZE test bed"
vendor "STMicroelectronics"
target "stm32f722xe"

nfcp "ser_usb"
log "uart_st"
log "usb_log"
disk "int" kind="int"
disk "ext" kind="sdcard"
usb-msc "int"
usb-msc "ext"
chain "/ext/nf/main.nfnet"
```

Version 1 has no connectors and no on-board devices. They wait for the GUI.

## Nodes

| Node              | Argument     | Properties           | Count         |
| ----------------- | ------------ | -------------------- | ------------- |
| `nodeflight-board`| none         | `version=1`          | once, first   |
| `name`            | display name | none                 | once          |
| `vendor`          | vendor name  | none                 | once          |
| `target`          | target       | none                 | once          |
| `nfcp`            | `per` tag    | none                 | one per NFCP port |
| `log`             | `per` tag    | none                 | one per log port |
| `disk`            | disk name    | `kind="int"` or `kind="sdcard"` | one per registered disk |
| `usb-msc`         | disk name    | none                 | one per disk exported over USB |
| `chain`           | file path    | none                 | at most once  |

Every argument is a quoted string. A node outside the table, a property
outside the table and child blocks are errors.

- `name` is the text that the GUI shows for the board.
- `target` is a target of `builddef/targets.pbb`, for example `stm32f746xg`.
  It equals the `target` of the `<name>.pbb` of the deployment.
- `nfcp` names the tag of the `per` line of the peripheral that a
  `mod - nfcp <tag> ...` line serves NFCP on.
- `log` names the tag of the `per` line of a `mod - stdout <tag>` line.
- `disk` names a disk that the firmware registers. `kind="int"` is the
  internal disk, named `int`, always present. `kind="sdcard"` is a disk that a
  `mod <disk> sdcard ...` line mounts under its name.
- `usb-msc` names a disk of a `mod - usb_msc <disk>` line. The disk has a
  `disk` node.
- `chain` is the file that `boot.nfnet` includes with an `inc` line after its
  stage, the entry point of the application configuration.

## Checking

```
python3 -I tools/board_check.py <deployment dir>
```

The tool parses `<dir>/board.nfboard` and compares it with `<dir>/<name>.pbb` and
`<dir>/boot.nfnet`, where `<name>` is the name of the directory:

- The first node is `nodeflight-board` with `version=1`.
- `target` equals the `target = "...";` line of the `.pbb`.
- Each `nfcp`, `log`, `disk` of kind `sdcard`, `usb-msc` and `chain` node has
  its line in `boot.nfnet`, and each such line has its node: the `mod` lines of
  the type `nfcp`, `stdout`, `sdcard` and `usb_msc` inside the stage, and the
  `inc` lines after it.
- The disk `int` is present with `kind="int"`.

`boot.nfnet` is read by words: `begin`, `end`, `mod <name> <type> <args>...`
and `inc <path>`; comment lines are skipped.

The tool prints nothing and exits with 0 when the files agree. Otherwise it
prints one line per difference to stderr and exits with 1:

```
[board error]: Invalid target stm32f746xg, expected stm32f722xe
[board error]: Missing nfcp ser_usb, in boot.nfnet
```

The build runs the check for every deployment whose `<name>.pbb` sets
`board = true;` and fails when it fails. The tests are in
`tools/board_check_tests.py`.
