# Filters

A filter passes a part of the frequencies of a signal and removes the rest. All frequencies of the filters are in rad/s: a frequency in Hz times 6.2832.

| Filter     | Passes                                    | Removes                                      | Use                                       |
| ---------- | ----------------------------------------- | -------------------------------------------- | ----------------------------------------- |
| `lowpass`  | Below the cut-off frequency               | Above it, by 20 dB per decade                | Noise of a sensor, with little delay      |
| `lowpass2` | Below the cut-off frequency, flat         | Above it, by 40 dB per decade                | More noise removed, with more delay       |
| `highpass` | Above the cut-off frequency               | A constant part and slow changes             | Offset or drift of a sensor               |
| `notch`    | All but a narrow band                     | The band around the center frequency         | Vibration of a motor at a known frequency |
| `bandpass` | The band around the center frequency      | All the rest, also a constant part           | One tone out of a signal                  |

The gain at the cut-off frequency is -3 dB. The width of `notch` and `bandpass` is the distance between the two frequencies at -3 dB, and does not depend on the center frequency.

## Three variants

Each filter exists as three modules:

| Module           | Task                                                  |
| ---------------- | ----------------------------------------------------- |
| `<name>_f`       | Filters a signal, with a fixed frequency              |
| `<name>_coef_f`  | Computes the coefficients from a frequency that moves |
| `<name>_apply_f` | Filters a signal with these coefficients              |

- **The frequency is fixed:** use `<name>_f`. It computes its coefficients once, at the load.
- **The frequency moves,** such as with the speed of a motor: use the pair. The coefficients are computed in each run, once for all signals that share the frequency.

A fixed filter and a pair at the same frequency give the same output.

### Fixed frequency

A low-pass of 100 Hz, and a notch at 200 Hz with a width of 20 Hz:

```
mod smooth lowpass_f loop gyro.x 628
mod clean notch_f loop smooth.out 1257 126
```

### Moving frequency

One `notch_coef_f` serves the three axes of a gyro. The lines of the filters follow the line of the coefficients, so they use the coefficients of the same run:

```
mod nc notch_coef_f loop motor_speed.out 126 300
mod nx notch_apply_f loop gyro.x nc.coef
mod ny notch_apply_f loop gyro.y nc.coef
mod nz notch_apply_f loop gyro.z nc.coef
```

The last word of a `<name>_coef_f` is `min`, the lowest frequency. A lower one counts as `min`. Without it, a motor that stands would move the notch to 0 rad/s, where it removes the rotation itself. The coefficients are valid from the load on, for `min`.

For a harmonic of the motor, multiply the speed before another `notch_coef_f`.

## Link of the coefficients

The coefficients of `lowpass2`, `notch` and `bandpass` are several numbers on one link, a vector: `float` with a [size](module_description_format.md#vectors). A vector connects only to an input of the same size.

| Pair                  | Type of `coef`  | Content                |
| --------------------- | --------------- | ---------------------- |
| `lowpass`, `highpass` | `float`         | a                      |
| `lowpass2`            | `float` size 3  | a1, a2, a3             |
| `notch`, `bandpass`   | `float` size 4  | S, C, k, m             |

- The coefficients of each filter have a quantity of their own, such as `notch_coef`. The host tools reject a link from the coefficients of one filter to another. **The firmware does not know quantities:** it loads a netlist with `bandpass_coef_f` in front of `notch_apply_f`, as both have the size 4, and any `float` in front of `lowpass_apply_f`.
- A monitor or a recorder shows no vector.

## Schedules

Both modules of a pair compute with the period of their schedule.

- **Vectors: both on the same schedule.** On two schedules, one can interrupt the other between two numbers, and the filter uses a mix of old and new ones. The host tools report such a link as an error; the firmware does not check it.
- **`lowpass` and `highpass`: also on two schedules with the same period.** One number is never half updated.

## Limits

With T as the period of the schedule, the load stops at the end of the stage for a constant outside of these limits. The netlist has the values in rad/s, 2π times those in Hz:

| Constant                                 | Lowest in rad/s | Lowest in Hz         | Highest in Hz    | At 1 kHz                           | At 8 kHz                           |
| ---------------------------------------- | --------------- | -------------------- | ---------------- | ---------------------------------- | ---------------------------------- |
| `cutoff`, `frequency`, `width` and `min` | 0.0001 / T      | 0.000016 of the rate | 0.45 of the rate | 0.016 to 450 Hz, 0.1 to 2827 rad/s | 0.13 to 3600 Hz, 0.8 to 22619 rad/s |

- The message names the constant and the schedule, such as `load: stop /int/boot.nfnet:12: Cutoff too high, sch loop`. The line is that of the filter.
- A frequency on a link is limited to `min` and to 0.45 of the rate.
- Below the lowest value, single precision is too coarse: at 0.0001 / T a low-pass settles within 0.03 %, at a tenth of that within 0.3 %. A slower schedule gives a lower limit.

Close to the highest value, `lowpass` and `highpass` differ from the filter that their cut-off frequency names. Up to a fifth of the rate is recommended.

## Start and invalid values

- **Start:** the first finite value sets the filter as if it had always been there. `lowpass`, `lowpass2` and `notch` start at the value, `highpass` and `bandpass` at 0. Before the first run, the output is 0.
- **NaN or infinity at `in`:** the run is skipped. The output and the state hold.
- **Values close to the limit of a float (3.4e38) at `notch` or `bandpass`:** the state can become too large. The run is skipped, and the next finite value starts the filter again.
- **NaN or infinity at the frequency:** the last finite frequency holds.

## Execution time

The filters have no loop, no table and no function of the math library in their runs, so the time does not depend on the value or on the frequency. Measured in processor cycles over 20000 runs, with moving frequencies, values at the limits, and NaN:

| Module                             | STM32F722, 216 MHz | nRF52840, 64 MHz |
| ---------------------------------- | ------------------ | ---------------- |
| `lowpass_f`, `highpass_f`          | 37 and 31          | 47 and 35        |
| `lowpass_apply_f`, `highpass_apply_f` | 31              | 36               |
| `lowpass_coef_f`, `highpass_coef_f` | 87                | 103 and 89       |
| `lowpass2_f`, `lowpass2_apply_f`   | 51                 | 77 and 59        |
| `lowpass2_coef_f`                  | 118                | 141              |
| `notch_f`, `bandpass_f`            | 75                 | 72 and 73        |
| `notch_apply_f`, `bandpass_apply_f` | 76                | 72 and 105       |
| `notch_coef_f`, `bandpass_coef_f`  | 97                 | 121 to 124       |

- These are the usual times with the code in the cache. Single runs were longer after another task had used the cache or the flash: up to 57 cycles on the STM32F722 and up to 16 on the nRF52840. The first run after the load took up to 297 cycles on the STM32F722.
- A run that is skipped is shorter, not longer.
- **The first run of `notch_apply_f` and `bandpass_apply_f`** computes the start with two divisions, as the coefficients are not known before. All other filters compute theirs at the load.

A notch for three axes takes 97 + 3 × 76 = 325 cycles, 1.5 µs, on the STM32F722.

## Math

T is the period of the schedule, w the frequency in rad/s and B the width in rad/s.

### Low-pass and high-pass of first order

```
a    = 1 - exp(-w T)

s    = s + a (in - s)
low  = s
high = in - s
```

`exp` is a polynomial for an eighth of w T. The step `e (2 - e)` then doubles the argument three times, as `1 - (1 - e)^2` is the same as squaring the exponential:

```
y = w T / 8
e = y (1 - y/2 + y^2/6 - y^3/24 + y^4/120 - y^5/720)
e = e (2 - e)      three times
a = e
```

### Low-pass of second order

A state variable filter, solved by the trapezoidal rule, with a flat response (Butterworth). It keeps its precision at low frequencies, where a biquad loses it. With `s = sin(w T / 2)` and `c = cos(w T / 2)`, both by polynomials:

```
q  = 1 / (1 + sqrt(2) s c)
a1 = c c q;   a2 = s c q;   a3 = s s q

v3 = in - s2
v1 = a1 s1 + a2 v3
v2 = s2 + a2 s1 + a3 v3
s1 = 2 v1 - s1;   s2 = 2 v2 - s2
low = v2
```

### Notch and band-pass

Both come from one all-pass. Its output A has the amplitude of the input at every frequency, and is turned by half a period at w:

```
notch    = (in + A) / 2
bandpass = (in - A) / 2
```

The width gives k and m at the load, the frequency gives S and C:

```
b = tan(B T / 2);   k = (1 - b) / (1 + b);   m = sqrt(1 - k k)
S = sin(w T);       C = cos(w T)

f  = m in - k s2
A  = k in + m s2
s1, s2 = S f + C s1,  S s1 - C f
```

Each of the two steps is a rotation, which keeps the energy of its values. The filter therefore stays bounded, however fast the frequency moves; a biquad can grow without limit. A tone that the notch follows is removed only as far as the notch keeps up: with a width of 20 Hz and a tone that moves by 1000 Hz per second, 1.3 % of it is left (simulated at 8 kHz).

## Modules

<!-- moddoc: chapters filter -->
