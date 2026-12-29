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
 * [ps] is PS-MPU-6000A-00 rev 3.4, the product specification, and [rm] RM-MPU-6000A-00 rev 4.0, the register map.
 */

#include "module/sensor/motion_mpu6000_md.h"
#include "module/sensor/mpu6x00.h"

static const mpu6x00_reg_t motion_mpu6000_config[] = {
    /*
     * No sleep, clock from the PLL with the x gyro ([rm] 4.30, pages 41 and 42): 1 % tolerance, the internal oscillator
     * has 5 % ([ps] 6.6, page 17, and 7, page 30)
     */
    {MPU6X00_REG_PWR_MGMT_1, 0x01},
    /* I2C_IF_DIS: SPI in place of I2C ([rm] 4.29, pages 39 and 40; [ps] page 33) */
    {MPU6X00_REG_USER_CTRL, 0x10},
    /*
     * DLPF_CFG 0: the gyroscope at 8 kHz; 7, the other value with 8 kHz, is reserved ([rm] 4.3, page 13). The
     * accelerometer runs at 1 kHz, so each of its samples repeats 8 times ([rm] 4.2, page 12)
     */
    {MPU6X00_REG_CONFIG, 0x00},
};

/* [rm] 4.34, page 46 */
static const uint8_t motion_mpu6000_who_am_i[] = {0x68};

static const mpu6x00_chip_t motion_mpu6000_chip = {
    .name = "MPU-6000",
    .who_am_i = motion_mpu6000_who_am_i,
    .who_am_i_count = sizeof(motion_mpu6000_who_am_i),
    .config = motion_mpu6000_config,
    .config_count = sizeof(motion_mpu6000_config) / sizeof(motion_mpu6000_config[0]),
    /* -521 LSB at 35 °C ([ps] 6.3, page 14); [rm] 4.19, page 31, rounds the offset to 36.53 °C */
    .temp_sensitivity = 340.0f,
    .temp_offset = 35.0f + 521.0f / 340.0f,
};

MD_STORAGE(motion_mpu6000, mpu6x00_t);

int motion_mpu6000_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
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
            .rate = MOTION_MPU6000_RATE_SCHEDULE,
        },
        storage);
}
