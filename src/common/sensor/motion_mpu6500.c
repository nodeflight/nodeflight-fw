/*
 * NodeFlight - platform for embedded control systems
 * Copyright (C) Max Sikström
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "common/sensor/motion_mpu6500_md.h"
#include "common/sensor/mpu6x00.h"

#define MPU6500_REG_ACCEL_CONFIG_2 29
#define MPU6500_REG_LP_ACCEL_ODR   30

static const mpu6x00_reg_t motion_mpu6500_config[] = {
    /* No sleep, internal oscillator */
    {MPU6X00_REG_PWR_MGMT_1, 0x00},
    /* DLPF_CFG 7: 3600 Hz bandwidth, 0.17 ms delay */
    {MPU6X00_REG_CONFIG, 0x07},
    /* A_DLPF_CFG 0 with the filter on: 460 Hz bandwidth, 1.94 ms delay, new values at 1 kHz (RM-MPU-6500A-00 rev 2.1,
     * 4.8, page 15) */
    {MPU6500_REG_ACCEL_CONFIG_2, 0x00},
    /* Not in use: only for the low power mode */
    {MPU6500_REG_LP_ACCEL_ODR, 0x0b},
};

/*
 * The MPU-6500, and the MPU-9250 and MPU-9255, which carry it beside a magnetometer: Linux drives the three with the
 * same registers, configuration and temperature scale (drivers/iio/imu/inv_mpu6050/inv_mpu_core.c, hw_info). The
 * documents of the latter two were not at hand.
 */
static const uint8_t motion_mpu6500_who_am_i[] = {0x70, 0x71, 0x73};

static const mpu6x00_chip_t motion_mpu6500_chip = {
    .name = "MPU-6500",
    .who_am_i = motion_mpu6500_who_am_i,
    .who_am_i_count = sizeof(motion_mpu6500_who_am_i),
    .config = motion_mpu6500_config,
    .config_count = sizeof(motion_mpu6500_config) / sizeof(motion_mpu6500_config[0]),
    /* 0 LSB at 21 °C (PS-MPU-6500A-01 rev 1.1, table 3, page 12) */
    .temp_sensitivity = 333.87f,
    .temp_offset = 21.0f,
};

int motion_mpu6500_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    return mpu6x00_init(
        md,
        name,
        &motion_mpu6500_chip,
        &(const mpu6x00_args_t) {
            .spi = IF_SPI(args[MOTION_MPU6500_ARG_SPI].iface),
            .pin_cs = IF_GPIO(args[MOTION_MPU6500_ARG_CS].iface),
            .pin_int = IF_GPIO(args[MOTION_MPU6500_ARG_INT].iface),
            .sched = args[MOTION_MPU6500_ARG_SCHEDULE].sched,
            .rate = MOTION_MPU6500_RATE_SCHEDULE,
        },
        storage);
}
