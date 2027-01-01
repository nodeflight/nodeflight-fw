# Receivers, motors and servos

These modules connect a control loop to a pilot and to actuators.

```mermaid
flowchart LR
  tx["Radio receiver"] --> rx["crsf, fport"]
  rx -- "channels -1 to 1" --> ctl["Control modules"]
  rx -- "failsafe" --> gate["Arming gate"]
  gate -- "permit" --> dshot
  ctl -- "throttle 0 to 1" --> dshot["dshot"] --> esc["ESC, motor"]
  ctl -- "position -1 to 1" --> servo["servo"] --> srv["Servo"]
  classDef hw fill:#fdf0e3,stroke:#d09a6a
  classDef mod fill:#eaf1fa,stroke:#7a9cc6
  class tx,esc,srv hw
  class rx,ctl,gate,dshot,servo mod
```

*Signal path from the pilot to the actuators. Only `dshot` needs a permit*

## Radio receivers

A receiver module can trigger a schedule at each frame of channels:

```
per rc uart6 pin_g14 pin_g09 dma_none dma_none
sch radio 2
mod rx crsf rc radio 250
```

| Property | `crsf` | `fport` |
| -------- | ------ | ------- |
| Protocol | CRSF, for ExpressLRS and Crossfire | FrSky F.Port |
| Serial port | 420000 baud, normal levels, one wire per direction | 115200 baud, inverted levels, [one wire](#wire-of-fport) |
| Analog channels, -1 to 1 | `ch1` to `ch16` | `ch1` to `ch16` |
| Digital channels, bool | None. Switches are analog, the ExpressLRS arming switch in `ch5` | `ch17`, `ch18` |
| Signal strength | `rssi_dbm` in dBm, `link_quality`, `snr` | `rssi`, 0 to 255 |
| `signal_loss` | After 100 ms without channels | After 50 ms without channels, or from the receiver |
| `failsafe` | After 1 s without channels | As `signal_loss` |
| Schedule without frames | Runs every 100 ms | Runs every 50 ms |
| Tested | ExpressLRS at 250 Hz (2026-12-28). nRF52840: generated frames at 250 and 1000 Hz | No recorded test |
| nRF52840 | `uart0` | No reception: no inverted levels |

Channels, `failsafe` and `signal_loss` have the same names and scale in both modules. Another receiver changes only its `per` and `mod` line. Full travel gives -1 to 1, and the module clamps extended travel.

- **Channels keep their last values after a signal loss.** The configuration has to act on `failsafe` or `signal_loss`.
- The frequency of `crsf` is the packet rate of the transmitter, 25 to 1000 Hz for ExpressLRS. It sets the nominal period of the schedule. The receiver does not report it.
- ExpressLRS sends link quality in `ch15` and signal strength in `ch16`, unless the link has 16 channels.
- `force_disarm` of `crsf` is true for one run after the command Force Disarm. The configuration leads it through `not_b` to the run criteria of the gate, in the same schedule and after the `crsf` line. Transmitters with this command are not known, so it does not replace an arming switch.

### Wire of fport

F.Port has one wire for both directions. `fport` only receives, so the wire goes to the RX pin, and the port has no TX pin:

```
per rc uart2 pin_none pin_d06 dma_none dma_none
mod rx fport rc radio
```

**Do not connect the wire to a TX pin.** A serial port drives its TX pin all the time, also while it sends nothing, and would work against the receiver.

## Motors with DShot

`dshot` drives one ESC, with one frame on each run of its schedule:

```
per motor_1 tim3_ch3 pin_b00 dma_1_7
mod throttle map_f radio rx.ch3 -1 1 0 1
mod - dshot motor_1 motor throttle.out gate.out 600
```

**A throttle of 0 turns the motor**, at the lowest speed. The motor stops without a valid permit.

| Situation | Output |
| --------- | ------ |
| Before the first run | Low, no frames |
| First 3 s of the schedule | Stop, also with a permit. The ESC arms itself on these frames |
| No valid permit, or an invalid throttle | Stop |
| Valid permit | Throttle: 0 gives the DShot value 48, 1 gives 2047 |
| Schedule faster than the frames | A frame on every second, third and so on run, whichever is the first after the end of the one before. Its values are those of its own run. This is the [fault](../runtime_log.md#faults) `dshot.rate`, and the log shows `Schedule faster than frames` with the ratio at the start |
| Schedule stopped | No frames. The ESC stops the motor by its own [failsafe](#failsafe-of-the-esc) |
| Schedule returns after 200 ms or more | Stop until the permit has been invalid once, see [Permits without a sequence](arming.md#permits-without-a-sequence). A pause that begins in the first 3 s does not count |

| Limit | Effect |
| ----- | ------ |
| Shortest time between frames of `dshot` | 32 µs at rate 600, 64 µs at rate 300 |
| Rates 300 and 600 kbit/s | All channels of one timer have the same rate |
| STM32 only | Other chips cannot send bursts. The log shows `No bursts` |
| ESC power later than the first 3 s, with a valid permit | The ESC gets no stop frames and does not arm. AM32 needs 1 s of them, after a start tune of 0.6 s or more |
| Gate armed within the first 3 s | The motor starts at the end of them |
| DShot commands | Not supported |

A disarm stops the motor with the next frame after the run of the gate. In a schedule faster than the frames, that is the next run with a frame.

### Failsafe of the ESC

An ESC without frames stops the motor by itself, after 0.5 s with AM32. `dshot` depends on this: a stopped schedule leaves the wire idle, the same as a broken signal wire.

- **The device needs ESCs with this failsafe.** The firmware cannot check it and has no replacement.
- The motor continues with the last throttle until the timeout.
- Test before the first flight, without propellers: the motor stops when the signal wire is disconnected.
- A motion sensor triggers its schedule for good samples only. During failed transfers, `dshot` in this schedule sends no frames.

### Speed of the motor

`dshot_bidir` also reads the motor speed from the same wire. The last word is the number of pole pairs, 7 for a motor with 14 magnets:

```
mod m1 dshot_bidir motor_1 motor throttle.out gate.out 600 7
```

| Limit | Value |
| ----- | ----- |
| Pin | STM32, no complementary output (`CHxN`) |
| Modules on one timer | All `dshot_bidir`, with the same rate and schedule |
| Shortest time between frames, with the answer | 99 µs at rate 600, 162 µs at rate 300. A schedule of 8 kHz needs rate 600 for a frame on each run |
| Run earlier than that, by jitter | Sends its frame if the answer is complete. Without a valid answer it sends none, as the ESC may still drive the wire, and the next run sends |
| Missing answer | `valid` is false, `speed` keeps its last value |
| Checksum | 4 bits. A disturbed answer can pass with a wrong speed, so a filter or controller has to tolerate single wrong values |

### Test status

All tests ran on the [Holybro Kakute F7 HDV](../kakute-f7-hdv.md) without propellers, at rate 600 and 1 kHz (2026-12-29).

| Function | Result | Not tested |
| -------- | ------ | ---------- |
| `dshot` | Four motors start with a permit and stop at its end, with a throttle up to 6.7 % | Rate 300, other schedule rates, a throttle above 12 % |
| ESC failsafe | Stop in less than 2 s after the last frame, judged by eye | Exact time, disconnected signal wire |
| `dshot_bidir` | One motor, 1640 to 2140 rpm, throttle up to 12 %. `valid` in all samples, with 2 samples per second | Comparison with another measurement, rate 300, other schedule rates, several instances |

## Servos

`servo` sends pulses at 50 Hz. The value -1 gives 1 ms, 0 gives 1.5 ms and 1 gives 2 ms:

```
per pwm_1 tim2_ch1 pin_a00 dma_none
mod - servo pwm_1 control position.out
```

| Situation | Output |
| --------- | ------ |
| Before the first run | Low, no pulses, also after a failed stage |
| Each run | Pulses of the value, from the next period of 20 ms on |
| NaN | **Pulses of the last value.** No pulses before the first other value |
| Schedule stopped | **Pulses of the last value** |
| Fault halt | Low, no pulses until a reset. A running pulse ends early |

- **`servo` has no permit input.** An ESC on servo pulses has no arming protection. [Servo with a permit](arming.md#servo-with-a-permit) shows a wiring that selects a safe position.
- A powered servo moves to the first value of the configuration. Most servos hold no position without pulses.
- With a debugger connected, a failed assert stops the core before the fault handler runs, and the pulses continue. See [Fault handlers](../module_structure.md#fault-handlers).

### Servo with a safe value for NaN

A calculation such as 0 divided by 0 gives NaN. Two modules in front of the servo select a safe value in this case:

```
var position_default float 0

mod position_ok threshold_f control position.out -1000000 0
mod position_safe select_f control position_ok.out position.out @position_default
mod - servo pwm_1 control position_safe.out
```

| `position.out` | Servo |
| -------------- | ----- |
| Number | `position.out`, limited to -1 and 1 |
| NaN, infinity below 0 | `position_default`, in the same run |
| Infinity above 0 | 1, the upper end |

- The three lines stay in this order, so that the servo gets the choice of the same run.
- **The example does not cover a stop of the schedule `control`:** the servo repeats its last pulse, whatever the value is.
- **A motor belongs on [`dshot`](#motors-with-dshot),** which stops it at NaN and without a permit. If its schedule stops, the frames end, and the [ESC](#failsafe-of-the-esc) stops the motor. An ESC on servo pulses has none of these, also with this example.

## Modules

<!-- moddoc: chapters receiver -->

<!-- moddoc: chapters output -->
