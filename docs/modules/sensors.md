# Motion sensors

A motion sensor is often the clock of a control loop: the module reads each sample and then triggers a schedule. Control modules in this schedule always work on a fresh sample.

```mermaid
flowchart LR
  chip["Sensor chip"] -- "data ready, 8 kHz" --> mod["Sensor module"]
  mod -- "angular rate, acceleration" --> ctl["Control modules"]
  mod -. "trigger" .-> ctl
  classDef hw fill:#fdf0e3,stroke:#d09a6a
  classDef mod fill:#eaf1fa,stroke:#7a9cc6
  class chip hw
  class mod,ctl mod
```

*Sample path from the chip to the control loop*

```
per imu_spi spi2 pin_d03 pin_c03 pin_c02 dma_1_4 dma_1_3
per imu_cs gpio_d04 pin_d04
per imu_int gpio_c00 pin_c00

sch gyro 6
mod imu motion_mpu6500 imu_spi imu_cs imu_int gyro
```

## Sensor comparison

| Property | `motion_mpu6000` | `motion_mpu6500` |
| -------- | ---------------- | ---------------- |
| Chips | MPU-6000 | MPU-6500, MPU-9250, MPU-9255 |
| New angular rate | 8 kHz | 8 kHz |
| Range of the angular rate | ±2000 °/s | ±2000 °/s |
| Range of the acceleration | ±8 g | ±8 g |

- The magnetometer of the MPU-9250 and MPU-9255 is not available.
- The axes are those of the chip. The configuration turns them to the axes of the device.
- The module applies no offset correction. An offset can come from a mean value with [`hold_f`](calculation.md#hold).

## Fault behaviour

The outputs keep the last good sample. One exception: a reset of the chip can cause a single run on wrong values before the schedule stops. With an MPU-6500, all outputs were 0 in this run, and stay 0 until the chip runs again.

| Fault | Schedule | Log |
| ----- | -------- | --- |
| Failed SPI transfer | No run for this sample | `[sensor error]: Failed SPI transfers of <chip>: <count>`, at most once per second |
| No interrupt for 2 ms | Stops for 0.4 s or more, while the module restarts the chip | `[sensor error]: No interrupt of <chip>, starts again` |
| Other chip, or no chip | Does not run. A new attempt follows after 1 s | `[sensor error]: Unknown chip <id>, expected <chip>` |
| No start of the chip | Does not run. A new attempt follows after 1 s | `[sensor error]: Cannot start <chip>, <reason>` |

The stop of 0.4 s is longer than the life of a [permit](../system/arming.md). An arming gate in the schedule of the sensor therefore needs the whole sequence again.

## Modules

<!-- moddoc: chapters sensor -->
