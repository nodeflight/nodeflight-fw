# NodeFlight

**Note: in early development. Infrastructure is still under construction. Feel free to contact for more information.**

NodeFlight is a platform for building embedded generic control systems, using node diagrams.

## Compilation and installation

Since NodeFlight is a platform for building control systems, it is recommended to look through the documentation prior to usage.

Information about configuration and installation is available in the [NodeFlight compilation and installation](install.md) documentation. For the Raspberry Pi Pico 2, which builds and has not run on hardware, see [Raspberry Pi Pico 2](pico2.md). For the axes of the motion sensor of the flight controller Holybro Kakute F7 HDV, and what is tested on it, see [Holybro Kakute F7 HDV](kakute-f7-hdv.md).

## Target platforms

NodeFlight is intended to be supported by multiple Cortex-M based systems, with hardware abstraction to make the system available for microcontrollers from multiple vendors.

Performance may vary between microcontrollers, which may limit number of nodes, and update frequency.

| Platform  | Status                                                                      |
| --------- | --------------------------------------------------------------------------- |
| stm32f722 | supported (primary development platform)                                    |
| stm32f746 | partial support                                                             |
| stm32f745 | partial support: motor outputs tested without propellers only               |
| stm32f765 | builds, not run on hardware                                                 |
| stm32f405 | builds, not run on hardware                                                 |
| stm32f411 | builds, not run on hardware                                                 |
| stm32f446 | builds, not run on hardware                                                 |
| nrf52840  | partial support                                                             |
| rp2354b   | builds, not run on hardware                                                 |
| rp2350a   | builds, not run on hardware                                                 |

## Building blocks

NodeFlight is implemented on top of FreeRTOS, which means FreeRTOS terminology is used for FreeRTOS specific functionality.

NodeFlight is built up of a set of main components:

| Component  | Short | Description                                                           | Comment                             |
| ---------- | ----- | --------------------------------------------------------------------- | ----------------------------------- |
| Peripheral | pp    | An generic peripheral, enabling access to I/O or similar. UARTs, SPI  | Implementation specific to platform |
| Resource   | rs    | A resource shared between peripherals. For example PINs, DMA          | Implementation specific to platform |
| Interface  | if    | An instance of a peripheral, for example UART3 with given pins        | Created by configuration            |
| Module     | md    | A type of node, which adds functionality to an instance               |                                     |
| Schedule   | sc    | A set of operations, added by modules, to be executed at a given rate |                                     |
| Links      | lk    | Pointers from module inputs to module outputs, `<module>.<output>`    |                                     |
| Config     | cf    | Loads the netlists and reports rejected lines                         |                                     |

For the declaration macros and how the parts interact, see [Module structure](module_structure.md). Each module C file has a description beside it, for host tooling and the source of its declarations in the firmware: see [Module description format](module_description_format.md). The module types, their arguments and outputs, and the units of their values are listed in [NodeFlight modules](module_descriptions.md). A description can name the shape that host tooling draws for the module: see [Symbol format](symbol_format.md). Each peripheral driver has one too, the source of its peripheral type declaration: see [Peripheral type descriptions](peripheral_descriptions.md). Each family of chips has a hardware description, the source of the peripheral instances, resources and memory maps of its chips: see [Hardware descriptions](hardware_descriptions.md). A board names itself and its chain loading setup in `board.nfboard`: see [Board metadata](board_metadata.md). The build collects these files per deployment for host tooling: see [Deployment catalog](catalog.md).

## Configuration

The configuration contains all mappings of the system. For information about configuration, see [NodeFlight configuration](configuration.md) for more information

The device reports the build ID of its firmware, the digest of the loaded configuration and the load status: see [Device identity and load status](identity.md).

## Simulation

Low-pass, high-pass, notch and band-pass filters, with a fixed frequency or one that moves: see [Filters](filters.md).

A configuration runs on the build machine in simulated time, with inputs from files or from a host: see [Simulation](simulation.md). The files of samples have the [record format](record_format.md), as have the files that a device records on its SD card: see [Recorders](configuration.md#recorders).

## NFCP - NodeFlight Control Protocol

Configuration and remote control is done via the NFCP protocol. For more information, see [NFCP specification](nfcp-specification.md).

# To be designed

The system is in early stage. Functionality still intended to be added:

- Out-of-tree modules, for application specific hardware, such as user interfaces

# License

GNU GPL v3 - see [LICENSE.md](LICENSE.md) for more information

A firmware image also contains third-party code. The licenses are compatible with the GPL v3; picolibc, whose license differs by file, is not checked for that:

| Part | In the images for | License | Text |
| ---- | ----------------- | ------- | ---- |
| FreeRTOS | all | MIT | `vendor/freertos/LICENSE.md` |
| FatFs | all | FatFs license, BSD with one clause | `vendor/fatfs/LICENSE.txt` |
| tinyprintf | all | LGPL-2.1-or-later or BSD-3-Clause, by choice | `vendor/tinyprintf/LICENSE.LGPL-2.1`, `LICENSE.BSD-new` |
| TinyUSB | all chips | MIT | `vendor/tinyusb/LICENSE` |
| CMSIS 6 of Arm, headers | all chips | Apache-2.0 | `vendor/arm/CMSIS_6/LICENSE` |
| CMSIS device files of ST | STM32 | Apache-2.0 | `vendor/stm32/cmsis_device_f4/LICENSE.md`, `cmsis_device_f7/LICENSE.md` |
| LL drivers of ST | STM32 | BSD-3-Clause | `vendor/stm32/stm32f4xx_hal_driver/LICENSE.md`, `stm32f7xx_hal_driver/LICENSE.md` |
| nrfx | nRF52 | BSD-3-Clause; its files `system_nrf52.c`, `system_nrf52.h`, `system_nrf52840.h` and `system_nrf52_approtect.h` Apache-2.0 | `vendor/nrf/nrfx/LICENSE` |
| Raspberry Pi Pico SDK, headers | RP2350 | BSD-3-Clause; its CMSIS file `system_RP2350.h` Apache-2.0 | `vendor/pico-sdk/LICENSE.TXT` |
| picolibc | all chips | Differs by file | `third-party-licenses/picolibc/COPYING.picolibc` of the toolchain |
| compiler-rt | all chips | Apache-2.0 with LLVM exception | `third-party-licenses/COMPILER-RT-LICENSE.txt` of the toolchain |

The toolchain is ATfE, which `configure.sh` unpacks to `assets/`. greatest (`vendor/greatest/LICENSE`, ISC) is in the unit tests only, and lead-lib in the build only.
