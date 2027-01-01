# Flashing

How to write the firmware and the configuration of a [deployment](deployments.md) to a board.

| Chip | Connection | Method |
| ---- | ---------- | ------ |
| STM32 | ST-LINK | [`tools/deploy.sh`](#stm32) |
| nRF52840 | J-Link | [`tools/deploy.sh`](#nrf52840) |
| RP2350 | USB, boot loader of the chip | Copy of a UF2 file, see [Raspberry Pi Pico 2](pico2.md#flashing). `tools/deploy.sh` refuses this chip, which has not run on hardware |

`tools/deploy.sh` needs [OpenOCD](install.md#programs) and access to the USB device of the debug probe. It builds the deployment and writes the program and the internal disk in one step:

```
./tools/deploy.sh deployments/nucleo-f722ze
```

Only the parts of the flash that the image covers are erased, and the first page of an nRF52840 whose [watchdog](#nrf52840) runs. [Board check](board_tools.md#board-check) tests the result over USB.

Other debug probes and programs can write `out/<name>/flash.hex`, which holds the program and the internal disk.

## STM32

`tools/flash_stm32.py` flashes over an ST-LINK. With several boards connected, `ST_SERIAL` selects one by the serial number of its ST-LINK. Without it, OpenOCD takes the first ST-LINK that it finds:

```
ST_SERIAL=<serial> ./tools/deploy.sh deployments/nucleo-f722ze
```

- **Wrong chip:** the script stops before the first write when the chip does not match the target of the deployment, with `[chip error]: Invalid chip for target`. The STM32F745 and the STM32F746 have the same identification, so it does not tell them apart.
- **USB port:** the script waits 2 s between the reset and the erase, because the USB port of the board leaves the bus in that time.
- **Other USB devices of ST:** they are not opened, such as a board in the STM32 boot loader.

## nRF52840

`tools/flash_nrf52.py` flashes over a J-Link. With several boards connected, `PROBE_SERIAL` selects one by the serial number of its J-Link:

```
PROBE_SERIAL=<serial> ./tools/deploy.sh deployments/nrf52840-dk
```

- **Settings of the chip:** the UICR stays as it is.
- **Watchdog:** if the watchdog of the firmware runs, the script also erases the first page and resets the chip by its pin, as nothing else stops the watchdog. If the J-Link has no connection to that pin, the script ends with `[watchdog error]`: press reset, and start it again.
- **Protected chip:** the script stops before any access to the memory of a chip with access port protection, with `[protection error]: Protected chip`. Such a chip opens only with an erase of the whole flash and the UICR, which the script does not do.
