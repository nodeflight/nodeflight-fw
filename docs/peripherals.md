# Peripherals of the chips

The names, resources and limits of the peripherals that a configuration uses. [Peripherals](system/building_blocks.md#peripherals) describes the concept, and [Hardware descriptions](hardware_descriptions.md) the source of the names.

## Resource slots

A [`per` line](configuration.md#per) names one resource per slot, in the order of this table. An unused slot takes `pin_none` or `dma_none`, where the peripheral allows it. The slot `dma_rx` of a `uart` takes `dma_none` only: the STM32 receives by interrupt.

| Type | STM32 | nRF52840 | RP2350 |
| ---- | ----- | -------- | ------ |
| `uart` | `tx`, `rx`, `dma_tx`, `dma_rx` | `pin_tx`, `pin_rx` | `tx`, `rx` |
| `spi` | `sck`, `mosi`, `miso`, `dma_tx`, `dma_rx` | `sck`, `mosi`, `miso` | `sck`, `mosi`, `miso`, `dma_tx`, `dma_rx` |
| `gpio` | `pin` | `pin` | `pin` |
| `timer` | `pin`, `dma` | None | None |
| `pwm` | None | `pin` | `pin` |
| `usb_vcp` | No slots | No slots | No slots |

## Peripheral names

The peripherals of each family:

| Type | STM32F7 | STM32F4 | nRF52840 | RP2350 |
| ---- | ------- | ------- | -------- | ------ |
| `uart` | `uart1` to `uart8` | `uart1` to `uart6` | `uart0`, `uart1` | `uart0`, `uart1` |
| `spi` | `spi1` to `spi6` | `spi1` to `spi5` | `spi0` to `spi2` | `spi0`, `spi1` |
| `gpio` | `gpio_a00`, ... | `gpio_a00`, ... | `gpio_0_00` to `gpio_1_15` | `gpio_00` to `gpio_47` |
| `timer`, `pwm` | `tim1_ch1`, ... | `tim1_ch1`, ... | `pwm0_ch0` to `pwm3_ch3` | `pwm0_a` to `pwm11_b` |
| `usb_vcp` | `usb_vcp`, `usb_vcp2` | `usb_vcp`, `usb_vcp2` | `usb_vcp`, `usb_vcp2` | `usb_vcp`, `usb_vcp2` |

- A chip can have fewer peripherals than its family. The RP2350A has `gpio_00` to `gpio_29` and `pwm0_a` to `pwm7_b`.
- The native target has `host_stdio` and `host_socket`, without slots.
- The hardware description of the family lists the resources that each slot accepts (`src/target/**/<family>.nfchip`, see [Hardware descriptions](hardware_descriptions.md)).
- The RP2350 targets build and have not run on hardware.

## Serial ports

| Property | STM32F7 | STM32F4 | nRF52840 | RP2350 |
| -------- | ------- | ------- | -------- | ------ |
| Inverted levels | Yes | No, external inverter needed | No, external inverter needed | Yes |
| Baud rate | Bus clock divided by 65535 to 16 | Bus clock divided by 65535 to 16 | 1200 to 1000000 | 9375000 divided by 65535 to 1 |
| Transfer | DMA or interrupt | DMA or interrupt | DMA, interrupt with a reader | Interrupt |

- A module that asks for inverted levels on a chip without them, such as `fport`, gets normal levels and a warning in the log: `[uart warning]: No inversion on F4, needs external inverter`.
- On the nRF52840, `uart0` receives and transmits. `uart1` only transmits, with `pin_none` for `pin_rx`.
- `uart0` with a reader takes an interrupt per byte and TIMER3: 15 % of the CPU for a continuous stream at 420000 baud, 2.5 % for `crsf` at 250 Hz.
- `uart0` does not keep a rate of 1000000 baud while it sends and receives at once: it sends with pauses, 588 ms in place of 500 ms for 50000 bytes, measured on an nRF52840-DK. No byte is lost. It keeps 460800 baud.
- The nRF52840 takes the closest divisor of 16 MHz, also for rates that its product specification does not list. 420000 baud runs at 421052, measured on an nRF52840-DK.

A port refuses a rate out of range with `[uart error]: Baud rate <n> out of range`. The module decides what follows, also for other refusals:

| Module | Reaction |
| ------ | -------- |
| `crsf`, `fport` | The load stops with `Cannot configure serial port` |
| `stdout`, `nfcp` | The load continues without this port, so another port keeps the board reachable. The log shows `[stdout error]` or `[nfcp error]`: `Cannot configure serial port`, if it has another port |

## SPI

| Family | Transfer | Limits |
| ------ | -------- | ------ |
| STM32, RP2350 | DMA with both streams, interrupt with `dma_none` in both | One stream alone stops the load with `Need both dma or none` |
| STM32F4 | As above | The DMA reaches SRAM only. A module that sends a constant from flash needs the interrupt |
| nRF52840 | Own DMA | Clock of 125, 250 or 500 kHz, 1, 2, 4 or 8 MHz: the fastest that the module accepts. `spi3` is not offered, as it can send corrupted data (Nordic errata, 198) |

## Pins

| Chip | Peripheral | Limit |
| ---- | ---------- | ----- |
| nRF52840 | `gpio` | All pins, `pin_0_00` to `pin_1_15` |
| nRF52840 | `uart`, `pwm` | 27 pins without the limit of 10 kHz in the product specification |
| nRF52840 | `spi` | These 27 pins, and P1.13 to P1.15 for the Arduino header of the nRF52840-DK |
| RP2350, revision A2 | `gpio` | The internal pull-down does not work (erratum RP2350-E9). An external one of 8.2 kOhm or less is needed. The log shows a warning |
| RP2350 | `pwm` | Both channels of a slice share their [rate](modules/timers_pins.md#rates-of-timers) |

An `spi` on P1.13 to P1.15 runs outside of the specification, which limits these pins to 10 kHz. An SD card there read 6000 blocks and stored a file of 1 MB at 8 MHz without an error. Other pins are the better choice where the wiring is free.
