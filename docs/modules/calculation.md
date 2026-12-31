# Calculation

Calculation modules form the control law. Each one does a single operation on each run of its schedule, so a graph shows the whole calculation. Modules run in the order of their `mod` lines: a module after its inputs uses values of the same run.

| Task | Modules |
| ---- | ------- |
| Arithmetic | `add_f`, `sub_f`, `mul_f`, `div_f`, `neg_f`, `sin_f` |
| [Limits](#limits-and-extremes) | `min_f`, `max_f`, `clamp_f`, `map_f` |
| [Switches and logic](#switches-and-logic) | `threshold_f`, `and_b`, `or_b`, `not_b` |
| [Selection](#selection) | `select_f` |
| [Hold](#hold) | `hold_f`, `hold_b`, `hold_i` |
| [Integration](#integrators) | `int_f`, `int_limit_f`, `int_wrap_f` |
| [Derivative](#derivatives) | `der_f` |
| Measurement | `time_diff_f`, `print_f` |

All outputs are 0 or false before the first run, with two exceptions:

- `int_wrap_f` starts at `min` if its interval excludes 0.
- `time_diff_f` starts at the nominal period of its schedule once its stage has started.

## Invalid numbers

An invalid number (NaN) or an infinity comes from a division by zero or a faulty input. Most modules pass it on, so the fault stays visible until a module ends it:

| Module | Output for NaN at the input |
| ------ | --------------------------- |
| `min_f`, `max_f`, `clamp_f`, `map_f` | NaN |
| `select_f`, `hold_f` | NaN, if the module passes or keeps this value |
| `threshold_f` | False |
| `int_f`, `int_limit_f`, `int_wrap_f`, also for an infinity | Unchanged sum |
| `der_f`, also for an infinity | Unchanged. The next step counts as one period |
| `dshot`, `dshot_bidir` | Motor stop |
| `servo` | **Last pulse**, see [Servos](receivers_outputs.md#servos) |

- `threshold_f` with a level below every valid value tests a number: `mod x_ok threshold_f loop x.out -1000000 0` is false for NaN and for an infinity below 0. With `mod x_safe select_f loop x_ok.out x.out @x_default`, a `servo` gets a safe value in place of NaN.

## Limits and extremes

`clamp_f` takes its limits from links. They can be parameters or calculated values. `map_f` clips to constant ends.

```
var speed_max float 0.8 0 1
var speed_min float 0 0 1
mod speed clamp_f loop wanted.out @speed_min @speed_max
```

| Situation | Output of `clamp_f` |
| --------- | ------------------- |
| Infinity at the input | Limit on that side |
| Infinity as a limit, on its own side | No limit on that side |
| `min` above `max` | `max` |

Calculated limits can cross by a rounding error. The output then differs from both limits by this error only.

## Switches and logic

`threshold_f` turns a switch on an analog channel into a bool. A hysteresis band prevents toggling by noise.

```
mod sw_light threshold_f radio rx.ch7 0 0.2
mod link_ok not_b radio rx.failsafe
mod light and_b radio sw_light.out link_ok.out
```

| Input `rx.ch7` | `sw_light.out` |
| -------------- | -------------- |
| Above 0.1 | True |
| Between -0.1 and 0.1 | Unchanged |
| Below -0.1 | False |

- A switch with three positions takes two instances, with the levels -0.5 and 0.5.
- Channels keep their last values after a signal loss. A switch therefore counts only together with `failsafe` or `signal_loss`, as in the example.
- `and_b` and `or_b` take one or more inputs, `add_f` any number.

## Selection

`select_f` passes `on` while `sel` is true, and `off` while it is false. Typical uses are manual and automatic operation, a failsafe value and two sets of gains.

```
var speed_safe float 0
mod speed_used select_f loop rx.failsafe @speed_safe speed.out
```

- The output changes at once, with a step between two different values.
- The unused input has no effect, also if it is NaN.
- `select_f` is no safety function. A motor stops by its [permit](../system/arming.md), not by a value of 0.

## Hold

`hold_f` follows a value while `follow` is true, and keeps the last value while it is false. Typical uses are a sensor offset and the last good value of a signal. The value is lost at a restart.

```
mod gyro_offset hold_f loop gyro_mean.out @calibrate
mod gyro_x sub_f loop imu.gyro_x gyro_offset.out
```

## Integrators

| Module | Limits | Reset | Typical use |
| ------ | ------ | ----- | ----------- |
| `int_f` | None | None | Sum over time |
| `int_limit_f` | Two links | Bool link and start value | Integral part of a controller |
| `int_wrap_f` | Wraps into an interval | None | Phase of a wave |

```
var ki float 0.5
var i_min float -0.3
var i_max float 0.3
mod i_in mul_f loop err.out @ki
mod i_part int_limit_f loop i_in.out disarmed.out - @i_min @i_max
```

Behaviour of `int_limit_f`:

| Situation | Output |
| --------- | ------ |
| `reset` true | `start`, or 0 with `-` in its place, within the limits |
| Sum at a limit | Leaves it in the first run with a step in the other direction |
| `min` above `max` | `max` |
| NaN at a limit | NaN in this run. The sum inside stays |
| NaN at `start` | NaN during a reset, otherwise no effect |
| Infinity at `start`, or a sum above the range of `float`, without a limit on that side | Infinity in this run. The sum inside stays |
| Before the first run | 0, also with limits that exclude 0 |

- The reset acts as long as `reset` is true. For a smooth change from manual operation, `start` holds the manual value until then.
- The sum starts at 0, not at `start`. For another start value, `reset` is true in the first run.
- `int_wrap_f` skips a step of more than 2^24 times its interval, and the sum stays unchanged. A `float` of that size has no digits left for the position in the interval.
- The integrators keep the rounding error of the sum and add it in the next run. A slow loop on a fast schedule therefore integrates small errors as well. A reset and an active limit clear this error in `int_limit_f`.

## Derivatives

A derivative amplifies noise at high frequencies. `der_f` therefore always contains a low-pass of first order. The last word is its cut-off frequency in rad/s, here 50 Hz:

```
mod rate der_f loop pos.out 314
```

A lower cut-off frequency gives less noise and more delay. Calculated for noise with a standard deviation of 0.01 at the input:

| Schedule | Cut-off | Noise of a plain difference | Noise of `der_f` | Output after a step of 1, plain and `der_f` | Delay of a signal of 5 Hz |
| -------- | ------- | --------------------------- | ---------------- | ------------------------------------------- | ------------------------- |
| 1 kHz    | 20 Hz   | 14.1                        | 1.2              | 1000 and 118                                | 14.1 degrees              |
| 1 kHz    | 50 Hz   | 14.1                        | 2.9              | 1000 and 270                                | 5.8 degrees               |
| 1 kHz    | 100 Hz  | 14.1                        | 5.3              | 1000 and 467                                | 3.0 degrees               |
| 8 kHz    | 100 Hz  | 113                         | 6.2              | 8000 and 604                                | 2.9 degrees               |

| Design choice | Recommendation |
| ------------- | -------------- |
| Cut-off frequency | Well above the bandwidth of the control loop, at most a fifth of the schedule rate |
| Controller input | Measured value, not the error: a set point step gives a peak otherwise |
| Angular rate | Gyroscope output in place of a derivative of the angle |
| Angle with a wrap | Not suitable: each wrap gives a peak |
| Steeper filtering | Additional [low-pass](../filters.md) before the module |

Skipped runs make the slope read too high: about 1.28 times with 22 % skipped runs.

## Execution time

Longest measured time of one run on the STM32F746 at 216 MHz, in processor cycles:

| Modules | Code and data in the cache | Caches empty | Longest, µs |
| ------- | -------------------------- | ------------ | ----------- |
| `not_b`, `select_f`, `hold_f`, `hold_b`, `hold_i` | 46 to 69 | 33 to 54 | 0.3 |
| `sub_f`, `mul_f`, `div_f`, `neg_f`, `min_f`, `max_f`, `map_f`, `threshold_f` | 44 to 99 | 32 to 87 | 0.5 |
| `lowpass_f`, `highpass_f`, `lowpass2_f` and their `_apply` forms | 101 to 146 | 104 to 151 | 0.7 |
| `add_f`, `and_b`, `or_b` with 2 to 8 inputs | 98 to 216 | 110 to 229 | 1.1 |
| `clamp_f` | 214 | 249 | 1.2 |
| `int_f`, `der_f`, `time_diff_f` | 135 to 200 | 181 to 264 | 1.2 |
| All `_coef` forms of the filters | 145 to 181 | 206 to 254 | 1.2 |
| `notch_f`, `bandpass_f` and their `_apply` forms | 170 to 187 | 193 to 279 | 1.3 |
| `int_limit_f` | 355 | 493 | 2.3 |
| `int_wrap_f`, input from -10 to 10 | 630 | Not measured | 2.9 |
| `sin_f` | 420 | 738 | 3.4 |
| `print_f`, for each line | 3861 | 3873, one run | 18 |

**Method:** a test firmware calls each module with interrupts off and counts the cycles, without those of an empty call. The inputs are 0, denormal, ordinary and very large numbers, infinity, NaN and 200000 random bit patterns. `sin_f` gets 4 million more, `print_f` 300. A range covers the modules of a group.

- **Other chips and clocks take other times.** The table holds for this chip and this clock only.
- **No proof of an upper limit.** The measurement looks for long times. A longer one can exist.
- **No interruptions.** Interrupts and tasks of a higher priority add their time to that of a run.
- `int_wrap_f` takes longer for a larger step, up to the limit of 2^24 times the interval. That time is not measured.
- Single runs of `print_f` took up to 199 µs. The log task and USB probably ran in between, since the critical sections of the RTOS enable the interrupts again. This is not confirmed.
- [Filters](../filters.md#execution-time) has the usual times of the filters on two other chips. They come from another method and do not compare with this table.

## Modules

<!-- moddoc: chapters math -->

<!-- moddoc: chapters signal -->
