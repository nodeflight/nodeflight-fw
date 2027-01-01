# Task priorities

Implementation of the [priority bands](../system/scheduling.md#priority-bands). `src/integration/sys_allocation.h` defines all task priorities and stack sizes.

## Tasks

Priority 16 is the highest. The level in a `sch` line, 0 to 7, adds to 8.

| Priority | Task | Created by |
| -------- | ---- | ---------- |
| 16 | `md mpu6x00 <name>` | `motion_mpu6000`, `motion_mpu6500` |
| 8 to 15 | `sc <name>` | `sch` line |
| 7 | `md crsf <name>`, `md fport <name>` | `crsf`, `fport` |
| 5 | `sys watchdog`: [feeds the watchdog](../module_structure.md#watchdog) every 20 ms | Startup |
| 4 | `sys usb` | First USB peripheral or module |
| 3 | `md recorder <name>` | `recorder` |
| 2 | `md nfcp <name>`, `md monitor <name>`, `md sdcard <name>` | `nfcp`, `monitor`, `sdcard` |
| 2 | `sys log`, `sys fault` | Startup |
| 1 | `main`: configuration load, then timing output every 10 s | Startup |
| 0 | `sys idle` | Startup |

## Interrupts

Priority 0 is the highest. The drivers in `src/target` set these values.

| Interrupt | STM32 | nRF52 | RP2350 |
| --------- | ----- | ----- | ------ |
| System time | 0 | 0 | None |
| Watchdog | 0 | None | None |
| SPI | 5 | 5 | 5 |
| Pin edge | 7 | 3 | 7 |
| Timer | 9 | 4 | 9 |
| Serial port | 10, 11 | 5 | 10 |
| USB | 12 | 6 | 12 |
| Kernel: tick and task switch | 15 | 7 | 15 |

A masked section in a task blocks all interrupts except the system time and the watchdog.

No interrupt runs code of a module. The interrupt of a timer or a pin edge [notifies a task](../module_structure.md#interfaces).

## Schedule sources

| Source class | Modules |
| ------------ | ------- |
| Hardware timer | `sch_timer` |
| Sensor driver | `motion_mpu6000`, `motion_mpu6500` |
| Receiver driver | `crsf`, `fport` |
| Other schedule | `sch_decim` |
| Simulated time | `sch_sim` |

[`heartbeat_monitor`](../modules/arming.md#heartbeat-of-a-schedule) is the schedule monitor.
