# CPU families

A board choice should not decide the application structure. The firmware therefore separates chip-specific code from everything else, and the same configuration concepts hold on every CPU family.

## Platform layer

```mermaid
flowchart TB
  app["Configuration"] --> mod["Modules"]
  mod --> core["Core<br/>loader, links, schedules, log"]
  mod --> ifc["Peripheral interfaces<br/>serial, SPI, timer, pin"]
  core --> rtos["FreeRTOS"]
  ifc --> drv["Drivers"]
  drv --> hw["Chip"]
  rtos --> hw
  boot["Clock setup, system time,<br/>reset, unique ID"] --> hw
  core --> boot
  classDef port fill:#eaf6ec,stroke:#7fb08a
  classDef plat fill:#fdf0e3,stroke:#d09a6a
  classDef none fill:#eeeeee,stroke:#555555
  class app,mod,core,ifc port
  class drv,boot plat
  class rtos,hw none
```

*Software layers. Green: portable. Orange: written for each CPU family. Grey: not part of NodeFlight*

- **Portable part.** Modules and core contain no chip registers. Most tests therefore run on a computer.
- **Platform part.** Each family has its own drivers for the four peripheral types, and its own clock and time functions.
- **Computer as platform.** The simulation is a further platform, with sockets and files in place of hardware.

The load stops when a module needs a function that the chip does not have, such as motor frames. Inverted serial levels are an exception: the driver only writes a warning to the log.

## Family comparison

| | STM32F4 | STM32F7 | nRF52840 | RP2350 |
| - | ------- | ------- | -------- | ------ |
| Core | Cortex-M4 | Cortex-M7 | Cortex-M4 | Cortex-M33, one of two cores used |
| Clock | 96 to 180 MHz | 216 MHz | 64 MHz | 150 MHz |
| Program memory | Internal flash | Internal flash with cache | Internal flash | Separate flash with cache |
| DMA | Shared streams, assigned by the configuration | As STM32F4 | Part of each peripheral | Shared channels, assigned by the configuration |
| Motor output with frames | Yes | Yes | No | No |
| Motor speed feedback | Yes | Yes | No | No |
| Servo output with pulses | Yes | Yes | Yes | Yes |
| Inverted serial levels | External inverter | Yes | External inverter | Yes |
| Update over USB, started by a host | Yes | Yes, except F765 in dual bank mode | No | No |
| Run on hardware | No | Yes, except F765 | Yes | No |

[Target platforms](../index.md#target-platforms) lists the status for each chip, and [Resource slots](../configuration.md#resource-slots) the peripherals.

## Design decisions

| Family | Decision | Reason |
| ------ | -------- | ------ |
| STM32F7 | RAM without data cache | DMA and cache would see different values. Buffers need no cache maintenance |
| STM32F7, F405 | Some RAM stays unused | The heap uses one continuous range |
| nRF52840 | Serial reception with a timer for the frame end | The serial port does not signal a pause on the line |
| All | System time never masked | Time stamps stay correct while other interrupts are off |

## Selection criteria

- **Motors with frame protocols** need an STM32.
- **Large recordings or many modules** need heap, see [Memory layout](memory.md#memory-layout).
- **Fast control loops** need processor speed. The timing figures in the log show the actual load for a configuration.
