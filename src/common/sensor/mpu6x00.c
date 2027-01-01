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

#include "core/module.h"
#include "core/peripheral.h"
#include "core/interface_types.h"
#include "core/scheduler.h"
#include "core/link.h"

#include "integration/rtos.h"

#include "FreeRTOS.h"
#include "task.h"

#include <stddef.h>
#include <math.h>
#include <string.h>

#include "core/fault_monitor.h"
#include "core/log.h"
#include "lib/arming.h"
#include "common/sensor/mpu6x00.h"

/* Specificataions from datasheet */
#define MPU6X00_SPI_FREQ_STARTUP_HZ 1000000UL
#define MPU6X00_SPI_FREQ_RUNNING_HZ 20000000UL
#define MPU6X00_SPI_MODE            SPI_MODE_TRAILING_HIGH

/*
 * Output scales of the configured ranges, by full scale over the 16-bit range. The datasheets give the accelerometer
 * sensitivity in LSB/g without a value of g: standard gravity. It is 4096 LSB/g at ±8 g (PS-MPU-6500A-01 rev 1.1,
 * page 10; PS-MPU-6000A-00 rev 3.4, page 13).
 */
#define MPU6X00_STANDARD_GRAVITY 9.80665f
#define MPU6X00_ACCEL_SCALE      (8.0f * MPU6X00_STANDARD_GRAVITY / 32768.0f)
#define MPU6X00_GYRO_SCALE       (2000.0f * (float) M_PI / (32768.0f * 180.0f))

/* The registers that the chips have in common */
#define MPU6X00_REG_SMPLRT_DIV        25
#define MPU6X00_REG_GYRO_CONFIG       27
#define MPU6X00_REG_ACCEL_CONFIG      28
#define MPU6X00_REG_INT_PIN_CFG       55
#define MPU6X00_REG_INT_ENABLE        56
#define MPU6X00_REG_ACCEL_XOUT_H      59
#define MPU6X00_REG_SIGNAL_PATH_RESET 104
#define MPU6X00_REG_PWR_MGMT_2        108
#define MPU6X00_REG_WHO_AM_I          117
#define MPU6X00_REG_READ              0x80

/* The byte received with the address, acceleration, temperature and gyro */
#define MPU6X00_SAMPLE_SIZE 15
_Static_assert(
    MPU6X00_SAMPLE_SIZE <= IF_SPI_STAGE_TRANSFER_MAX,
    "length of a transfer of a stage");

/* From a failed startup to the next one */
#define MPU6X00_RETRY_MS 1000

#define MPU6X00_NOTIFY_INT     0x00000001
#define MPU6X00_NOTIFY_START   0x00000002
#define MPU6X00_NOTIFY_TIMEOUT pdMS_TO_TICKS(2)

/* From the end of the startup to the first interrupt, at most */
#define MPU6X00_FIRST_MS 100

typedef enum mpu6x00_startup_e {
    MPU6X00_STARTUP_DONE = 0,
    MPU6X00_STARTUP_TRANSFER_FAILED,
    MPU6X00_STARTUP_UNKNOWN_CHIP,
    MPU6X00_STARTUP_NO_INTERRUPT
} mpu6x00_startup_t;

typedef struct mpu6x00_s {
    const mpu6x00_chip_t *chip;

    if_spi_handle_t spi;
    if_gpio_handle_t pin_cs;
    if_gpio_handle_t pin_int;

    rtos_task_t *task;
    RTOS_TASK_STACK_MODULE(MPU6X00) task_stack;

    sc_handle_t sched;

    /* The address of a sample, then 0. In RAM, since the DMA of the STM32F4 does not reach the flash */
    uint8_t tx_sample[MPU6X00_SAMPLE_SIZE];

    float out_gyro[3];
    float out_acc[3];
    float out_temp;

    fault_monitor_t *fault_spi;
    fault_monitor_t *fault_stopped;
    /* Not each attempt: the first of a row that fails for the same reason */
    fault_monitor_t *fault_start;
} mpu6x00_t;

/* Of the module types that call mpu6x00_init(), so that the struct stays in this file */
MD_STORAGE(motion_mpu6000, mpu6x00_t);
MD_STORAGE(motion_mpu6500, mpu6x00_t);

static void mpu6x00_task(void *storage);

/*
 * The chip select stays low for tHD.CS, 500 ns after the last clock at 1 MHz (PS-MPU-6500A-01 rev 1.1, table 7, page
 * 16; PS-MPU-6000A-00 rev 3.4, 6.8, page 19)
 */
static int mpu6x00_configure_startup(
    mpu6x00_t *mpu)
{
    return if_spi_configure(
        mpu->spi,
        &(const if_spi_cf_t) {
            .max_baud_rate = MPU6X00_SPI_FREQ_STARTUP_HZ,
            .mode = MPU6X00_SPI_MODE,
            .cs = mpu->pin_cs,
            .cs_hold_us = 1,
        });
}

static int mpu6x00_configure_running(
    mpu6x00_t *mpu)
{
    return if_spi_configure(
        mpu->spi,
        &(const if_spi_cf_t) {
            .max_baud_rate = MPU6X00_SPI_FREQ_RUNNING_HZ,
            .mode = MPU6X00_SPI_MODE,
            .cs = mpu->pin_cs,
        });
}

int mpu6x00_init(
    const md_decl_t *md,
    const char *name,
    const mpu6x00_chip_t *chip,
    const mpu6x00_args_t *args,
    void *storage)
{
    mpu6x00_t *mpu = storage;
    int status;

    mpu->chip = chip;
    mpu->spi = args->spi;
    mpu->pin_cs = args->pin_cs;
    mpu->pin_int = args->pin_int;
    mpu->sched = sc_get_handle(args->sched);
    mpu->tx_sample[0] = MPU6X00_REG_READ | MPU6X00_REG_ACCEL_XOUT_H;

    if (mpu6x00_configure_startup(mpu) != 0) {
        return -1;
    }

    if (0 != sc_configure_source(args->sched, 1.0f / args->rate)) {
        return -1;
    }

    status = lk_register(
        md,
        name,
        &mpu->out_gyro[0],
        &mpu->out_gyro[1],
        &mpu->out_gyro[2],
        &mpu->out_acc[0],
        &mpu->out_acc[1],
        &mpu->out_acc[2],
        &mpu->out_temp);
    if (status < 0) {
        return -1;
    }

    mpu->fault_spi = fault_monitor_register("sensor.spi", name);
    mpu->fault_stopped = fault_monitor_register("sensor.stopped", name);
    mpu->fault_start = fault_monitor_register("sensor.start", name);
    if (mpu->fault_spi == NULL || mpu->fault_stopped == NULL || mpu->fault_start == NULL) {
        return -1;
    }

    /* The interrupt needs the task. That waits for the start below, so with a busy interrupt line it never uses the
     * bus */
    if (RTOS_TASK_MODULE(MPU6X00, name, &mpu->task, &mpu->task_stack, mpu6x00_task, mpu) < 0) {
        return -1;
    }

    status = if_gpio_configure(
        mpu->pin_int,
        &(const if_gpio_cf_t) {
            .mode = GPIO_MODE_IN_EDGE,
            .u.in_edge =
                {
                    .pull = GPIO_PULL_NONE,
                    .edge = GPIO_EDGE_FALLING,
                    .event = {.task = mpu->task, .bits = MPU6X00_NOTIFY_INT},
                },
        });
    if (status != 0) {
        return -1;
    }

    rtos_task_notify(mpu->task, RTOS_NOTIFY_EVENT, MPU6X00_NOTIFY_START);
    return 0;
}

/**
 * Transfers a register and its value at MPU6X00_SPI_FREQ_STARTUP_HZ
 *
 * @param received takes the byte received with the value, unless the transfer fails
 * @return false if the transfer fails
 */
static bool mpu6x00_transfer_reg(
    mpu6x00_t *mpu,
    uint8_t reg,
    uint8_t value,
    uint8_t *received)
{
    uint8_t rx_buf[2];
    int status;

    status = if_spi_transfer(mpu->spi, (uint8_t[]) {reg, value}, rx_buf, 2, SPI_CS_RELEASE);
    /*
     * The chip select stays high for a while before the next transfer. The datasheets give no time for it; on the
     * bench, writes back to back to a MPU-6500 are lost with the F7 I-cache on, which shortens the gap between them,
     * and kept with 1 us.
     */
    rtos_busy_wait_us(1);
    if (status != 0) {
        return false;
    }
    *received = rx_buf[1];
    return true;
}

static bool mpu6x00_write_reg(
    mpu6x00_t *mpu,
    uint8_t reg,
    uint8_t value)
{
    uint8_t unused;

    return mpu6x00_transfer_reg(mpu, reg, value, &unused);
}

/**
 * Resets the chip, checks its type and configures it
 *
 * @param who_am_i takes the type that the chip reports, 0x00 or 0xff without a chip; not set if a transfer fails
 * @return MPU6X00_STARTUP_DONE for the chip of the module, which then samples; its first sample is not read
 */
static mpu6x00_startup_t mpu6x00_startup(
    mpu6x00_t *mpu,
    uint8_t *who_am_i)
{
    uint8_t i;
    bool ok = true;

    /* Bit 7, DEVICE_RESET */
    ok &= mpu6x00_write_reg(mpu, MPU6X00_REG_PWR_MGMT_1, 0x80);
    rtos_delay(rtos_ms_to_ticks(100));

    /* Gyroscope, accelerometer and temperature */
    ok &= mpu6x00_write_reg(mpu, MPU6X00_REG_SIGNAL_PATH_RESET, 0x07);
    rtos_delay(rtos_ms_to_ticks(100));

    ok &= mpu6x00_transfer_reg(mpu, MPU6X00_REG_READ | MPU6X00_REG_WHO_AM_I, 0, who_am_i);
    if (!ok) {
        return MPU6X00_STARTUP_TRANSFER_FAILED;
    }
    if (memchr(mpu->chip->who_am_i, *who_am_i, mpu->chip->who_am_i_count) == NULL) {
        return MPU6X00_STARTUP_UNKNOWN_CHIP;
    }

    for (i = 0; i < mpu->chip->config_count; i++) {
        ok &= mpu6x00_write_reg(mpu, mpu->chip->config[i].reg, mpu->chip->config[i].value);
    }
    /* All axes on */
    ok &= mpu6x00_write_reg(mpu, MPU6X00_REG_PWR_MGMT_2, 0x00);
    /* Every sample of the 8 kHz */
    ok &= mpu6x00_write_reg(mpu, MPU6X00_REG_SMPLRT_DIV, 0x00);
    /* No self test, ±2000 °/s */
    ok &= mpu6x00_write_reg(mpu, MPU6X00_REG_GYRO_CONFIG, 0x18);
    /* No self test, ±8 g */
    ok &= mpu6x00_write_reg(mpu, MPU6X00_REG_ACCEL_CONFIG, 0x10);

    /*
     * bit 7 - 1 = active low
     * bit 6 - 0 = push-pull
     * bit 5 - 1 = held until cleared, 0 = pulse of 50 us
     * bit 4 - 1 = cleared by any read
     * bit 3-0 - fsync and bypass, 0 = disabled
     */
    ok &= mpu6x00_write_reg(mpu, MPU6X00_REG_INT_PIN_CFG, 0xb0);
    /* The reset moves the pin to low, its level at rest until the setup: that edge is not a sample */
    rtos_task_notify_wait(RTOS_NOTIFY_EVENT, UINT32_MAX, NULL, 0);
    /* Data ready */
    ok &= mpu6x00_write_reg(mpu, MPU6X00_REG_INT_ENABLE, 0x01);
    if (!ok) {
        return MPU6X00_STARTUP_TRANSFER_FAILED;
    }
    if (!rtos_task_notify_wait(RTOS_NOTIFY_EVENT, UINT32_MAX, NULL, rtos_ms_to_ticks(MPU6X00_FIRST_MS))) {
        return MPU6X00_STARTUP_NO_INTERRUPT;
    }
    return MPU6X00_STARTUP_DONE;
}

/**
 * Starts the chip, and tries again until it samples: it finds a chip that gets power later
 */
static void mpu6x00_start(
    mpu6x00_t *mpu)
{
    uint8_t who_am_i;
    mpu6x00_startup_t result;
    mpu6x00_startup_t reported = MPU6X00_STARTUP_DONE;

    mpu6x00_configure_startup(mpu);
    while ((result = mpu6x00_startup(mpu, &who_am_i)) != MPU6X00_STARTUP_DONE) {
        if (result != reported) {
            fault_monitor_report(mpu->fault_start);
            if (result == MPU6X00_STARTUP_UNKNOWN_CHIP) {
                log_println("[sensor error]: Unknown chip 0x%02x, expected %s", who_am_i, mpu->chip->name);
            } else {
                log_println(
                    "[sensor error]: Cannot start %s, %s",
                    mpu->chip->name,
                    result == MPU6X00_STARTUP_NO_INTERRUPT ? "no interrupt" : "SPI transfer failed");
            }
            reported = result;
        }
        rtos_delay(rtos_ms_to_ticks(MPU6X00_RETRY_MS));
    }
    mpu6x00_configure_running(mpu);
}

/**
 * @return the signed big endian value at buf
 */
static float mpu6x00_raw(
    const uint8_t *buf)
{
    return (float) (int16_t) ((uint16_t) buf[0] << 8 | buf[1]);
}

/**
 * Reads the registers of a sample, from MPU6X00_REG_ACCEL_XOUT_H on, which releases the interrupt pin:
 *
 * 1 - accel x, y, z
 * 7 - temperature
 * 9 - gyro x, y, z
 *
 * @return false if the transfer fails
 */
static inline bool mpu6x00_read_sample(
    mpu6x00_t *mpu,
    uint8_t rx_buf[MPU6X00_SAMPLE_SIZE])
{
    if (if_spi_transfer(mpu->spi, mpu->tx_sample, rx_buf, MPU6X00_SAMPLE_SIZE, SPI_CS_RELEASE) == 0) {
        return true;
    }
    fault_monitor_report(mpu->fault_spi);
    return false;
}

/**
 * Brings the interrupts back after a time without one
 *
 * The pin is low while a sample waits, as after a failed transfer, and the next edge comes after a read. It is also low
 * at rest in a chip that has lost its setup. So the sample is read and dropped: it can have other ranges. Only a chip
 * with its setup sends an interrupt after that.
 *
 * @return true after an interrupt, false if the chip has stopped
 */
static bool mpu6x00_resume(
    mpu6x00_t *mpu)
{
    uint8_t rx_buf[MPU6X00_SAMPLE_SIZE];
    bool released = false;

    while (!released && !if_gpio_get_value(mpu->pin_int)) {
        released = mpu6x00_read_sample(mpu, rx_buf);
        if (rtos_task_notify_wait(RTOS_NOTIFY_EVENT, UINT32_MAX, NULL, MPU6X00_NOTIFY_TIMEOUT)) {
            return true;
        }
    }
    return false;
}

void mpu6x00_task(
    void *storage)
{
    mpu6x00_t *mpu = storage;
    uint8_t rx_buf[MPU6X00_SAMPLE_SIZE];
    uint32_t notify_value;
    int i;

    /* An edge before the start carries no data to read: the startup resets the device */
    do {
        rtos_task_notify_wait(RTOS_NOTIFY_EVENT, UINT32_MAX, &notify_value, RTOS_WAIT_FOREVER);
    } while (!(notify_value & MPU6X00_NOTIFY_START));

    /* If the board has different power rails, give the system some margin to power up */
    rtos_delay(rtos_ms_to_ticks(100));
    mpu6x00_start(mpu);

    for (;;) {
        rtos_task_notify_wait(RTOS_NOTIFY_EVENT, UINT32_MAX, &notify_value, MPU6X00_NOTIFY_TIMEOUT);

        if (!(notify_value & MPU6X00_NOTIFY_INT) && !mpu6x00_resume(mpu)) {
            fault_monitor_report(mpu->fault_stopped);
            /*
             * The startup alone can be shorter than the life of a permit. A gate in the schedule of the sensor would
             * stay armed then, and the motors would go on with a sensor that has just started
             */
            rtos_delay(rtos_ms_to_ticks(ARMING_LIFETIME_MS));
            mpu6x00_start(mpu);
            continue;
        }
        /* No sample: the outputs keep the last good one, and the schedule does not run on it a second time */
        if (!mpu6x00_read_sample(mpu, rx_buf)) {
            continue;
        }

        for (i = 0; i < 3; i++) {
            mpu->out_acc[i] = mpu6x00_raw(&rx_buf[1 + 2 * i]) * MPU6X00_ACCEL_SCALE;
            mpu->out_gyro[i] = mpu6x00_raw(&rx_buf[9 + 2 * i]) * MPU6X00_GYRO_SCALE;
        }
        mpu->out_temp = mpu6x00_raw(&rx_buf[7]) / mpu->chip->temp_sensitivity + mpu->chip->temp_offset;

        sc_trigger_handle(mpu->sched);
    }
}
