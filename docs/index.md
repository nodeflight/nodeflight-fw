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

A control system is a set of modules, linked output to input and run by schedules. [System overview](system/index.md) describes the parts and how they work together. NodeFlight runs on FreeRTOS, and FreeRTOS terms are used for what FreeRTOS provides.

| Task                                     | Page                                                      |
| ---------------------------------------- | --------------------------------------------------------- |
| Write a configuration                    | [NodeFlight configuration](configuration.md)              |
| Find the cause of a load error           | [Load errors](load_errors.md)                             |
| Read the log of a running device         | [Timing and faults in the log](runtime_log.md)            |
| Connect a peripheral of the chip         | [Peripherals of the chips](peripherals.md)                |
| Choose modules, with arguments and units | [Modules](module_descriptions.md)                         |
| Filter a signal                          | [Filters](filters.md)                                     |
| Run a configuration on the build machine | [Simulation](simulation.md)                               |
| Record values on the device              | [Recorders](modules/recorder.md)                          |
| Identify firmware and configuration      | [Device identity and load status](identity.md)            |
| Talk to the device from a host           | [NFCP specification](nfcp-specification.md), the NodeFlight Control Protocol |

## Description files

Firmware and host tools share one source for what a module, peripheral, chip or board is. [Description files](system/descriptions.md) shows how they fit together.

| Describes                                   | File          | Format                                                     |
| ------------------------------------------- | ------------- | ---------------------------------------------------------- |
| A module type                               | `.nfmod`      | [Module description format](module_description_format.md)  |
| The shape that host tools draw for a module | `.nfsym`      | [Symbol format](symbol_format.md)                          |
| A peripheral type                           | `.nfperiph`   | [Peripheral type descriptions](peripheral_descriptions.md) |
| A family of chips                           | `.nfchip`     | [Hardware descriptions](hardware_descriptions.md)          |
| A board                                     | `.nfboard`    | [Board metadata](board_metadata.md)                        |
| All of them, for one deployment             | `catalog/`    | [Deployment catalog](catalog.md)                           |
| Recorded samples                            | `.nfrec`      | [Record format](record_format.md)                          |

[Module structure](module_structure.md) describes how the firmware implements modules and peripherals.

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
