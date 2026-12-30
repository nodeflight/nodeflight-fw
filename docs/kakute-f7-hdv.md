# Holybro Kakute F7 HDV

The deployment `kakute-f7-hdv` runs NodeFlight on the flight controller Holybro Kakute F7 HDV: target `stm32f745xg`, with an MPU-6000 as motion sensor, an SD card and four motor outputs. The pins are in `boot.nfnet` and `defaults.nfnet` of the deployment.

## Sensor axes

The sensor is turned on the board. With the arrow of the board to the nose, the axes of `motion_mpu6000` are:

| Axis | Direction   | Positive angular rate |
| ---- | ----------- | --------------------- |
| x    | To the left | Nose down             |
| y    | To the tail | Left side down        |
| z    | Up          | Nose to the left      |

At rest and level, `accel_z` is about +9.8 m/s². Nose down gives a positive `accel_y`, right side down a positive `accel_x`.

## Measured values

Measured on one board, lying still, after one power-on, at a sensor temperature of 42 °C. The offset differs between sensors and changes with the temperature: measure it at each start.

| Output    | Mean          | RMS noise    |
| --------- | ------------- | ------------ |
| `gyro_x`  | -0.0464 rad/s | 0.0023 rad/s |
| `gyro_y`  | 0.0140 rad/s  | 0.0021 rad/s |
| `gyro_z`  | 0.0110 rad/s  | 0.0016 rad/s |
| `accel_x` | 0.21 m/s²     | 0.032 m/s²   |
| `accel_y` | -0.13 m/s²    | 0.031 m/s²   |
| `accel_z` | 10.14 m/s²    | 0.046 m/s²   |

- The schedule of the sensor runs at 8 kHz: 3103088 runs in 388 s. The longest time between two runs is 552 µs.
- The longest time in which no gyro axis changes its value is 1.7 ms, in 15 s of samples.

## Tested on the board

| Function                                | State |
| --------------------------------------- | ----- |
| USB: NFCP, log, update of the firmware  | Tested |
| SD card                                 | Tested |
| CRSF receiver on UART4                  | Tested |
| Motion sensor: axes, noise, rate        | Tested |
| Motion sensor that stops answering      | Not tested. The tests with an MPU-6500 do not show how an MPU-6000 behaves after a reset |
| Motor outputs 1 to 4 with `dshot`       | Tested at DShot 600 with a schedule of 1 kHz, each output alone and all four with the same throttle, without propellers, throttle at most 6.7 %. Not tested: DShot 300, other rates of the schedule, a different throttle on each output |
| Motor output 1 with `dshot_bidir`       | Tested at DShot 600 with a schedule of 1 kHz, without a propeller, throttle limited to 12 % |
| Motor outputs 2 to 4 with `dshot_bidir` | Not tested |
| End of the frames while a motor runs    | Tested on output 1 with `dshot`: the ESC stops the motor, see [Failsafe of the ESC](modules/receivers_outputs.md#failsafe-of-the-esc). Not tested on outputs 2 to 4 |
