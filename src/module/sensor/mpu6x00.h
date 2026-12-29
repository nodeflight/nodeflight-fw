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
 * The common part of the modules motion_mpu6500 and motion_mpu6000: the InvenSense chips share the bus protocol, the
 * reset and the data registers
 */

#pragma once

#include "core/interface_types.h"
#include "core/module.h"
#include "core/scheduler.h"

#include <stdint.h>

/* Registers that differ between the chips */
#define MPU6X00_REG_CONFIG     26
#define MPU6X00_REG_USER_CTRL  106
#define MPU6X00_REG_PWR_MGMT_1 107

typedef struct mpu6x00_reg_s {
    uint8_t reg;
    uint8_t value;
} mpu6x00_reg_t;

typedef struct mpu6x00_chip_s {
    /* For the log */
    const char *name;
    /* The values of the register WHO_AM_I that the module accepts */
    const uint8_t *who_am_i;
    uint8_t who_am_i_count;
    /* Written after the reset, before the registers that the chips have in common; the first one ends the sleep mode */
    const mpu6x00_reg_t *config;
    uint8_t config_count;
    /* Temperature in LSB/°C, and in °C at the raw value 0 */
    float temp_sensitivity;
    float temp_offset;
} mpu6x00_chip_t;

/* The interfaces of an instance, from the arguments of its module, and the rate that its description gives */
typedef struct mpu6x00_args_s {
    if_spi_t *spi;
    if_gpio_t *pin_cs;
    if_gpio_t *pin_int;
    sc_t *sched;
    /* Nominal rate of sched in Hz */
    float rate;
} mpu6x00_args_t;

/* An instance, the storage of each module type */
typedef struct mpu6x00_s {
    const mpu6x00_chip_t *chip;

    if_spi_t *spi;
    if_gpio_t *pin_cs;
    if_gpio_t *pin_int;

    rtos_task_t *task;

    sc_t *sched;

    float out_gyro[3];
    float out_acc[3];
    float out_temp;
} mpu6x00_t;

/**
 * Initializes a module instance: registers the outputs gyro, acceleration and temperature, and starts its task
 *
 * @param chip constant data of the chip, used for the life of the instance
 * @param storage of the instance, a zeroed mpu6x00_t
 * @return 0, or -1 on failure
 */
int mpu6x00_init(
    const md_decl_t *md,
    const char *name,
    const mpu6x00_chip_t *chip,
    const mpu6x00_args_t *args,
    void *storage);
