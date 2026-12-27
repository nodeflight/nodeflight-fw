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

/*
 * [ps] is PS-MPU-6000A-00 rev 3.4. The register map, RM-MPU-6000A-00, was not at hand: what is marked [bf] or [px4]
 * rests on the drivers of Betaflight (https://github.com/betaflight/betaflight at 2e1a9a9, accgyro_spi_mpu6000.c and
 * accgyro_mpu.h) and PX4 (https://github.com/PX4/PX4-Autopilot, InvenSense_MPU6000_registers.hpp).
 */

#include "module/sensor/motion_mpu6000_md.h"
#include "module/sensor/mpu6x00.h"

static const mpu6x00_reg_t motion_mpu6000_config[] = {
    /*
     * No sleep, clock from the PLL with the x gyro: 1 % tolerance, the internal oscillator has 5 % ([ps] 6.6, page 17,
     * and 7, page 30). Value 1: [bf]
     */
    {MPU6X00_REG_PWR_MGMT_1, 0x01},
    /* I2C_IF_DIS, for a chip on SPI ([ps] page 33). Bit 4: [bf], [px4] */
    {MPU6X00_REG_USER_CTRL, 0x10},
    /* DLPF_CFG 0, the only value with 8 kHz ([ps] 6.6, page 17). 7 is reserved: [px4] */
    {MPU6X00_REG_CONFIG, 0x00},
};

/* [bf], [px4] */
static const uint8_t motion_mpu6000_who_am_i[] = {0x68};

static const mpu6x00_chip_t motion_mpu6000_chip = {
    .name = "MPU-6000",
    .who_am_i = motion_mpu6000_who_am_i,
    .who_am_i_count = sizeof(motion_mpu6000_who_am_i),
    .config = motion_mpu6000_config,
    .config_count = sizeof(motion_mpu6000_config) / sizeof(motion_mpu6000_config[0]),
    /* -521 LSB at 35 °C ([ps] 6.3, page 14) */
    .temp_sensitivity = 340.0f,
    .temp_offset = 35.0f + 521.0f / 340.0f,
};

int motion_mpu6000_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args)
{
    return mpu6x00_init(
        md,
        name,
        &motion_mpu6000_chip,
        &(const mpu6x00_args_t) {
            .spi = IF_SPI(args[MOTION_MPU6000_ARG_SPI].iface),
            .pin_cs = IF_GPIO(args[MOTION_MPU6000_ARG_CS].iface),
            .pin_int = IF_GPIO(args[MOTION_MPU6000_ARG_INT].iface),
            .sched = args[MOTION_MPU6000_ARG_SCHEDULE].sched,
        });
}
