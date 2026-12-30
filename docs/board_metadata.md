# NodeFlight board metadata

A host tool needs to know which serial port speaks NFCP and which disks a board has before it connects. `/int/board.nfboard` states this for the setup that `boot.nfnet` makes.

```mermaid
flowchart LR
  B["board.nfboard"] <-->|"compared by the build"| N["boot.nfnet"]
  B -->|"compared by the build"| T["Target of the deployment"]
  B --> I["/int of the device"] --> H["Host tool"]
  B --> C["Catalog"] --> H
  N --> F["Firmware"]
  classDef a fill:#fff3c4,stroke:#b8962e
  classDef t fill:#eaf1fa,stroke:#7a9cc6
  class B,N a
  class T,I,C,H,F t
```

*The firmware serves the file and never parses it. The build keeps it equal to what the firmware loads.*

The file is in the [KDL subset](module_description_format.md#kdl-subset) of the description files:

```kdl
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

Version 1 has no connectors and no on-board devices.

## Nodes

| Node               | Argument                                             | Matching line of `boot.nfnet`     | Count                  |
| ------------------ | ---------------------------------------------------- | --------------------------------- | ---------------------- |
| `nodeflight-board` | none, property `version=1`                           |                                   | once, first            |
| `name`             | Name that the GUI shows                              |                                   | once                   |
| `vendor`           | Name of the vendor                                   |                                   | once                   |
| `target`           | Target of `builddef/targets.pbb`, that of the deployment |                               | once                   |
| `nfcp`             | Tag of a `per` line                                  | `mod - nfcp <tag> ...`            | one per NFCP port      |
| `log`              | Tag of a `per` line                                  | `mod - stdout <tag>`              | one per log port       |
| `disk`             | `int` with `kind="int"`, always present              |                                   | once                   |
| `disk`             | Name of a disk with `kind="sdcard"`                  | `mod <disk> sdcard ...`           | one per card           |
| `usb-msc`          | Name of a disk with a `disk` node                    | `mod - usb_msc <disk>`            | one per disk over USB  |
| `chain`            | Path of the application configuration                | `inc <path>` after the stage      | at most once           |

Every argument is a quoted string. Another node or property, and a child block, are errors.

## Checking

The build runs the check for every deployment whose `<name>.pbb` sets `board = true;`. By hand:

```
python3 -I tools/board_check.py <deployment dir>
```

It compares both ways: each node has its line in `boot.nfnet`, and each such line has its node. `target` equals the `target` of `<name>.pbb`, where `<name>` is the name of the directory. Without a difference it prints nothing and exits with 0. Otherwise it prints a line per difference to stderr and exits with 1:

```
[board error]: Invalid target stm32f746xg, expected stm32f722xe
[board error]: Missing nfcp ser_usb, in boot.nfnet
```

The tests are in `tools/board_check_tests.py`.
