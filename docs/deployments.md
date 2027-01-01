# Deployments

A deployment adapts the firmware to one board. It selects the chip target and holds the board configuration: pins, host connection, log and storage. The application stays separate, so one board serves several applications.

```mermaid
flowchart LR
  fw["Firmware<br/>per chip target"] --> img["Flash image"]
  dep["Deployment<br/>board configuration"] --> img
  img --> dev["Device"]
  app["Application<br/>configuration on a card"] --> dev
  classDef a fill:#eaf1fa,stroke:#7a9cc6
  classDef b fill:#fdf0e3,stroke:#d09a6a
  classDef c fill:#eeeeee,stroke:#555555
  class fw,img a
  class dep,app b
  class dev c
```

*Deployment parts. The application can also be part of the deployment*

## Examples

The directory `deployments/` contains examples. [Target platforms](index.md#target-platforms) lists the test status for each chip.

| Example | CPU family | Purpose | Status |
| ------- | ---------- | ------- | ------ |
| `kakute-f7-hdv` | STM32F7 | Flight controller, see [Holybro Kakute F7 HDV](kakute-f7-hdv.md) | Runs on hardware |
| `openfc-lite` | RP2350 | Flight controller with SD card | Builds, not run on hardware |
| `nucleo-f722ze` | STM32F7 | Development board with SD card | Runs on hardware |
| `nucleo-f746zg` | STM32F7 | Development board with SD card | Runs on hardware |
| `nrf52840-dk` | nRF52 | Development board without SD card, with a complete example control loop | Runs on hardware |
| `pico2` | RP2350 | Development board, see [Raspberry Pi Pico 2](pico2.md) | Builds, not run on hardware |
| `native` | Computer | Minimal program, prints the log | Runs |
| `native-sim` | Computer | Control loop in [simulated time](simulation.md) | Runs |

## Files

A deployment is a directory `deployments/<name>/`. `deployments/deployments.pbb` lists the names.

| File | Content |
| ---- | ------- |
| `<name>.pbb` | [Definition](#definition) for the build |
| `boot.nfnet` | [Configuration](configuration.md) that the firmware loads first |
| Further `.nfnet` files | Files that `boot.nfnet` includes |
| `board.nfboard` | [Board metadata](board_metadata.md), optional |

### Definition

`<name>.pbb` has these fields:

| Field | Content |
| ----- | ------- |
| `target` | Target of `builddef/targets.pbb` that the deployment runs |
| `files` | Files for the root of the internal disk, `/int`. **A file that is not listed is not on the disk** |
| `board` | `true` for a deployment with a `board.nfboard`. The build then compares it with `boot.nfnet` and the target, and fails on a difference |

## Output

The default build writes to `out/<name>/`. A change of a listed file, a module description or the program builds these files again.

| File | Content | Written for |
| ---- | ------- | ----------- |
| `l1conf.img` | Image of the [internal disk](#internal-disk) | All |
| `flash.hex` | The program and the internal disk, for [flashing](flashing.md) | Target of a chip |
| `flash.uf2` | The same as a UF2 file | Target with a UF2 family ID |
| `catalog/` | Description files of the deployment and its target, for host tools, see [Deployment catalog](catalog.md) | All |
| `board.stamp` | Mark of a passed comparison of `board.nfboard` | `board = true;` |

### Internal disk

The image is a FAT file system with the label `NFL1CONF`. It holds:

- The files of `files`
- `modules/`: the module descriptions of the target
- `modules/build.id`: the [build ID](identity.md#build-id) of the program that they belong to

The image fills the region `__l1conf_start` to `__l1conf_end` of the program. On a chip this is the region `FLASH_L1CONF`: the last flash sector, or the sectors of `l1conf` in the [hardware description](hardware_descriptions.md#memory).
