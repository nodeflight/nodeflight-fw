# Timers and pins

## Schedule sources

A timer gives a schedule a fixed rate, and `sch_decim` derives slower schedules from it:

```
per tim_control tim4_ch1 pin_none dma_none
sch control 5
sch slow 1
mod - sch_timer tim_control control 1000
mod - sch_decim control slow 20
```

`slow` runs once in 20 runs of `control`, at 50 Hz. The firmware calculates its period from the real rate of the timer.

[Sensors](sensors.md) and [receivers](receivers_outputs.md#radio-receivers) trigger schedules too.

## Rates of timers

All channels of a timer share its clock and period, and therefore its rate. The first `mod` line on a timer sets the rate. Different rates need channels of different timers.

| Chip | `<timer>` | Lowest rate |
| ---- | --------- | ----------- |
| STM32 | `tim<n>` | 1 Hz |
| nRF52840 | `pwm<n>`, a unit of 4 channels | 4 Hz |
| RP2350 | `pwm<n>`, a slice of 2 channels | 9 Hz |

The timer takes the closest rate that its hardware can produce, and the log shows it, such as `[timer]: tim4 rate 7000.03 Hz, wanted 7000`. Integrators and filters calculate with the real rate.

| Situation | Result |
| --------- | ------ |
| Rate up to 1 kHz | Error below 0.01 % |
| Higher rate | Error grows with the rate, at most 0.5 % for `sch_timer` |
| Rate not possible | The load stops with `No rate <f> on <timer>` |
| Other rate on the same timer | The load stops with `Other rate on <timer>` |
| Rate below about 10 Hz | Divide a faster schedule with `sch_decim` |

`servo` needs a period of 20 ms, so `sch_timer` with another rate needs another timer.

## Pins

```
per led gpio_b07 pin_b07
per button gpio_c13 pin_c13
mod user gpio_in button slow none false
mod - gpio_out led slow user.out false
```

The last word of both modules is `active_low`: `true` for a pin whose low level means on.

| Module | Phase | Pin |
| ------ | ----- | --- |
| `gpio_out` | Before the `mod` line | Input, floating. A relay needs an external resistor |
| `gpio_out` | From the load to the first run | Off level |
| `gpio_out` | Each run | Level of the bool |
| `gpio_in` | Each run | Read once. A shorter pulse is lost, and a bouncing contact is visible |

## Modules

<!-- moddoc: chapters timer_pin -->

<!-- moddoc: chapters schedule -->
