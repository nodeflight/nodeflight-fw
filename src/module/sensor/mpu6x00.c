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
#include "systime.h"

#include <stddef.h>
#include <math.h>
#include <string.h>

#include "core/log.h"
#include "module/sensor/mpu6x00.h"

/* Specificataions from datasheet */
#define MPU6X00_SPI_FREQ_STARTUP_HZ 1000000UL
#define MPU6X00_SPI_FREQ_RUNNING_HZ 20000000UL
#define MPU6X00_SPI_MODE            SPI_MODE_TRAILING_HIGH

#define MPU6X00_SAMPLE_RATE 8000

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

/* From a failed check of the chip to the next one */
#define MPU6X00_RETRY_MS 1000

#define MPU6X00_NOTIFY_INT     0x00000001
#define MPU6X00_NOTIFY_TIMEOUT pdMS_TO_TICKS(2)

typedef struct mpu6x00_s mpu6x00_t;

struct mpu6x00_s {
    const mpu6x00_chip_t *chip;

    if_spi_t *spi;
    if_gpio_t *pin_cs;
    if_gpio_t *pin_int;

    rtos_task_t *task;

    sc_t *sched;

    float out_gyro[3];
    float out_acc[3];
    float out_temp;
};

static void mpu6x00_task(void *storage);

static void mpu6x00_wakeup(void *storage);

int mpu6x00_init(
    const md_decl_t *md,
    const char *name,
    const mpu6x00_chip_t *chip,
    const mpu6x00_args_t *args)
{
    mpu6x00_t *mpu;
    int status;

    mpu = rtos_malloc(sizeof(mpu6x00_t));

    mpu->chip = chip;
    mpu->spi = args->spi;
    mpu->pin_cs = args->pin_cs;
    mpu->pin_int = args->pin_int;
    mpu->sched = args->sched;

    status = mpu->spi->configure(
        mpu->spi,
        &(const if_spi_cf_t) {
            .max_baud_rate = MPU6X00_SPI_FREQ_STARTUP_HZ,
            .mode = MPU6X00_SPI_MODE,
        });
    if (status != 0) {
        return -1;
    }

    status = mpu->pin_cs->configure(
        mpu->pin_cs,
        &(const if_gpio_cf_t) {
            .mode = GPIO_MODE_OUT,
        });
    if (status != 0) {
        return -1;
    }
    mpu->pin_cs->set_value(mpu->pin_cs, true);

    if (0 != sc_configure_source(mpu->sched, 1.0f / MPU6X00_SAMPLE_RATE)) {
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

    /* Before the task, so a busy interrupt line fails the init without a task left behind */
    status = mpu->pin_int->configure(
        mpu->pin_int,
        &(const if_gpio_cf_t) {
            .mode = GPIO_MODE_IN_EDGE,
            .u.in_edge =
                {
                    .pull = GPIO_PULL_NONE,
                    .edge = GPIO_EDGE_FALLING,
                    .callback = mpu6x00_wakeup,
                    .storage = mpu,
                },
        });
    if (status != 0) {
        return -1;
    }

    RTOS_TASK_MODULE(MPU6X00, name, &mpu->task, mpu6x00_task, mpu);
    return 0;
}

static void mpu6x00_wakeup(
    void *storage)
{
    mpu6x00_t *mpu = storage;
    /* An edge before the task exists carries no data to read: the startup of the task resets the device */
    if (mpu->task != NULL) {
        rtos_task_notify_from_isr(mpu->task, RTOS_NOTIFY_EVENT, MPU6X00_NOTIFY_INT);
    }
}

/**
 * Transfers a register and its value at MPU6X00_SPI_FREQ_STARTUP_HZ
 *
 * @return the byte received with the value
 */
static uint8_t mpu6x00_transfer_reg(
    mpu6x00_t *mpu,
    uint8_t reg,
    uint8_t value)
{
    uint8_t rx_buf[2];
    uint32_t start;

    mpu->pin_cs->set_value(mpu->pin_cs, false);
    mpu->spi->transfer(mpu->spi, (uint8_t[]) {reg, value}, rx_buf, 2);
    /*
     * CS stays low for tHD.CS, 500 ns after the last clock at 1 MHz (PS-MPU-6500A-01 rev 1.1, table 7, page 16;
     * PS-MPU-6000A-00 rev 3.4, 6.8, page 19), and high for a while before the next transfer. The datasheets give no
     * time for the latter; on the bench, writes back to back to a MPU-6500 are lost with the F7 I-cache on, which
     * shortens the gap between them, and kept with 1 us. Two steps of the 1 us counter take at least 1 us.
     */
    start = systime_get_runtime();
    while (systime_get_runtime() - start < 2) {
    }
    mpu->pin_cs->set_value(mpu->pin_cs, true);
    start = systime_get_runtime();
    while (systime_get_runtime() - start < 2) {
    }
    return rx_buf[1];
}

static void mpu6x00_write_reg(
    mpu6x00_t *mpu,
    uint8_t reg,
    uint8_t value)
{
    mpu6x00_transfer_reg(mpu, reg, value);
}

/**
 * Resets the chip, checks its type and configures it
 *
 * @param who_am_i takes the type that the chip reports, 0x00 or 0xff without a chip
 * @return true for the chip of the module, which then samples
 */
static bool mpu6x00_startup(
    mpu6x00_t *mpu,
    uint8_t *who_am_i)
{
    uint8_t i;

    /* Bit 7, DEVICE_RESET */
    mpu6x00_write_reg(mpu, MPU6X00_REG_PWR_MGMT_1, 0x80);
    vTaskDelay(pdMS_TO_TICKS(100));

    /* Gyroscope, accelerometer and temperature */
    mpu6x00_write_reg(mpu, MPU6X00_REG_SIGNAL_PATH_RESET, 0x07);
    vTaskDelay(pdMS_TO_TICKS(100));

    *who_am_i = mpu6x00_transfer_reg(mpu, MPU6X00_REG_READ | MPU6X00_REG_WHO_AM_I, 0);
    if (memchr(mpu->chip->who_am_i, *who_am_i, mpu->chip->who_am_i_count) == NULL) {
        return false;
    }

    for (i = 0; i < mpu->chip->config_count; i++) {
        mpu6x00_write_reg(mpu, mpu->chip->config[i].reg, mpu->chip->config[i].value);
    }
    /* All axes on */
    mpu6x00_write_reg(mpu, MPU6X00_REG_PWR_MGMT_2, 0x00);
    /* Every sample of the 8 kHz */
    mpu6x00_write_reg(mpu, MPU6X00_REG_SMPLRT_DIV, 0x00);
    /* No self test, ±2000 °/s */
    mpu6x00_write_reg(mpu, MPU6X00_REG_GYRO_CONFIG, 0x18);
    /* No self test, ±8 g */
    mpu6x00_write_reg(mpu, MPU6X00_REG_ACCEL_CONFIG, 0x10);

    /*
     * bit 7 - 1 = active low
     * bit 6 - 0 = push-pull
     * bit 5 - 1 = held until cleared, 0 = pulse of 50 us
     * bit 4 - 1 = cleared by any read
     * bit 3-0 - fsync and bypass, 0 = disabled
     */
    mpu6x00_write_reg(mpu, MPU6X00_REG_INT_PIN_CFG, 0xb0);
    /* Data ready */
    mpu6x00_write_reg(mpu, MPU6X00_REG_INT_ENABLE, 0x01);
    return true;
}

/**
 * @return the signed big endian value at buf
 */
static float mpu6x00_raw(
    const uint8_t *buf)
{
    return (float) (int16_t) ((uint16_t) buf[0] << 8 | buf[1]);
}

void mpu6x00_task(
    void *storage)
{
    mpu6x00_t *mpu = storage;
    uint8_t tx_buf[16];
    uint8_t rx_buf[16];
    uint32_t notify_value;
    uint8_t who_am_i;
    bool reported = false;
    int i;

    for (i = 0; i < 16; i++) {
        tx_buf[i] = 0;
    }

    /* If the board has different power rails, give the system some margin to power up */
    vTaskDelay(pdMS_TO_TICKS(100));

    /* Without its chip the module never triggers the schedule, but it finds a chip that gets power later */
    while (!mpu6x00_startup(mpu, &who_am_i)) {
        if (!reported) {
            log_println("[sensor error]: Unknown chip 0x%02x, expected %s", who_am_i, mpu->chip->name);
            reported = true;
        }
        vTaskDelay(pdMS_TO_TICKS(MPU6X00_RETRY_MS));
    }

    /*
     * Reconfigure driver for higher speed
     */
    mpu->spi->configure(
        mpu->spi,
        &(const if_spi_cf_t) {
            .max_baud_rate = MPU6X00_SPI_FREQ_RUNNING_HZ,
            .mode = MPU6X00_SPI_MODE,
        });

    for (;;) {
        rtos_task_notify_wait(RTOS_NOTIFY_EVENT, UINT32_MAX, &notify_value, MPU6X00_NOTIFY_TIMEOUT);

        /* Abort request if interrupt hasn't triggered (active low). failsafe */
        if (!(notify_value & MPU6X00_NOTIFY_INT) && mpu->pin_int->get_value(mpu->pin_int)) {
            continue;
        }
        /*
         * Read all values:
         *
         * 59 - accel x high
         * 60 - accel x low
         * 61 - accel y high
         * 62 - accel y low
         * 63 - accel z high
         * 64 - accel z low
         * 65 - temperature high
         * 66 - temperature low
         * 67 - gyro x high
         * 68 - gyro x low
         * 69 - gyro y high
         * 70 - gyro y low
         * 71 - gyro z high
         * 72 - gyro z low
         */
        tx_buf[0] = MPU6X00_REG_READ | MPU6X00_REG_ACCEL_XOUT_H;
        tx_buf[1] = 0;
        mpu->pin_cs->set_value(mpu->pin_cs, false);
        mpu->spi->transfer(mpu->spi, tx_buf, rx_buf, 15);
        mpu->pin_cs->set_value(mpu->pin_cs, true);

        for (i = 0; i < 3; i++) {
            mpu->out_acc[i] = mpu6x00_raw(&rx_buf[1 + 2 * i]) * MPU6X00_ACCEL_SCALE;
            mpu->out_gyro[i] = mpu6x00_raw(&rx_buf[9 + 2 * i]) * MPU6X00_GYRO_SCALE;
        }
        mpu->out_temp = mpu6x00_raw(&rx_buf[7]) / mpu->chip->temp_sensitivity + mpu->chip->temp_offset;

        sc_trigger(mpu->sched);
    }
}
