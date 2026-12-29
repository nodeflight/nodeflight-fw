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
 * Runs the modules motion_mpu6500 and motion_mpu6000 on a sensor in memory: a register file behind the SPI and GPIO
 * interfaces. Its interrupt pin stays low, so the module reads a sample at each of its timeouts.
 */

#include "core/identity.h"
#include "core/interface_types.h"
#include "core/link.h"
#include "core/log.h"
#include "core/module.h"
#include "core/scheduler.h"
#include "integration/rtos.h"
#include "module/sensor/motion_mpu6000_md.h"
#include "module/sensor/motion_mpu6500_md.h"

#include "greatest.h"
#include "integration/test/test_alloc.h"

#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MPU6X00_TEST_REGS 128

typedef struct mpu6x00_test_sensor_s {
    /* First, so the interface is the sensor */
    if_spi_t spi;
    if_gpio_t cs;
    if_gpio_t irq;

    uint32_t baud_rate;
    volatile uint8_t who_am_i;
    uint8_t regs[MPU6X00_TEST_REGS];
    /* The registers written since the reset */
    bool written[MPU6X00_TEST_REGS];
    /* A transfer that a chip does not allow: a write or a register other than a data register above 1 MHz */
    volatile bool bad_transfer;
    /* Each transfer fails, and leaves other bytes in the rx buffer */
    volatile bool fail;
    volatile uint32_t resets;
} mpu6x00_test_sensor_t;

static mpu6x00_test_sensor_t mpu6x00_test_sensors[3];

static int mpu6x00_test_spi_configure(
    if_spi_t *iface,
    const if_spi_cf_t *config)
{
    ((mpu6x00_test_sensor_t *) iface)->baud_rate = config->max_baud_rate;
    return 0;
}

static int mpu6x00_test_spi_transfer(
    if_spi_t *iface,
    const uint8_t *tx_buf,
    uint8_t *rx_buf,
    int length)
{
    mpu6x00_test_sensor_t *sensor = (mpu6x00_test_sensor_t *) iface;
    uint8_t reg = tx_buf[0] & 0x7f;
    int i;

    if (sensor->baud_rate > 1000000 && !(tx_buf[0] & 0x80 && reg >= 58 && reg + length - 2 <= 72)) {
        sensor->bad_transfer = true;
    }
    if (sensor->fail) {
        memset(rx_buf, 0x55, length);
        return -1;
    }
    memset(rx_buf, 0, length);
    if (tx_buf[0] & 0x80) {
        for (i = 1; i < length; i++) {
            rx_buf[i] = (reg + i - 1 == 117) ? sensor->who_am_i : sensor->regs[reg + i - 1];
        }
    } else if (reg == 107 && tx_buf[1] & 0x80) {
        memset(sensor->written, 0, sizeof(sensor->written));
        sensor->resets++;
    } else {
        sensor->regs[reg] = tx_buf[1];
        sensor->written[reg] = true;
    }
    return 0;
}

static int mpu6x00_test_gpio_configure(
    if_gpio_t *iface,
    const if_gpio_cf_t *config)
{
    return 0;
}

static void mpu6x00_test_gpio_set(
    if_gpio_t *iface,
    bool value)
{
}

static bool mpu6x00_test_gpio_get(
    if_gpio_t *iface)
{
    return false;
}

static const md_decl_t *mpu6x00_test_decl(
    const char *name)
{
    int i;

    for (i = 0; i < md_get_decl_count(); i++) {
        if (strcmp(md_get_decl_by_id(i)->name, name) == 0) {
            return md_get_decl_by_id(i);
        }
    }
    return NULL;
}

/**
 * Creates an instance of the module on a sensor, and its schedule, both named name
 */
static bool mpu6x00_test_create(
    mpu6x00_test_sensor_t *sensor,
    const char *module,
    const char *name,
    uint8_t who_am_i)
{
    static const uint8_t data[14] = {
        /* Acceleration 4096, -4096 and -32768: 1 g, -1 g and the end of the range */
        0x10,
        0x00,
        0xf0,
        0x00,
        0x80,
        0x00,
        /* Temperature 340 */
        0x01,
        0x54,
        /* Gyroscope 164, -164 and 32767: 10 °/s, -10 °/s and the end of the range */
        0x00,
        0xa4,
        0xff,
        0x5c,
        0x7f,
        0xff};
    static const if_gpio_t gpio = {
        .configure = mpu6x00_test_gpio_configure,
        .set_value = mpu6x00_test_gpio_set,
        .get_value = mpu6x00_test_gpio_get,
    };
    const md_decl_t *decl = mpu6x00_test_decl(module);
    md_arg_t args[4];

    _Static_assert(
        (int) MOTION_MPU6500_ARG_SPI == (int) MOTION_MPU6000_ARG_SPI &&
            (int) MOTION_MPU6500_ARG_SCHEDULE == (int) MOTION_MPU6000_ARG_SCHEDULE,
        "the arguments of both modules have the same order");
    sensor->spi.configure = mpu6x00_test_spi_configure;
    sensor->spi.transfer = mpu6x00_test_spi_transfer;
    sensor->cs = gpio;
    sensor->irq = gpio;
    sensor->who_am_i = who_am_i;
    memcpy(&sensor->regs[59], data, sizeof(data));

    args[MOTION_MPU6500_ARG_SPI].iface = &sensor->spi.header;
    args[MOTION_MPU6500_ARG_CS].iface = &sensor->cs.header;
    args[MOTION_MPU6500_ARG_INT].iface = &sensor->irq.header;
    args[MOTION_MPU6500_ARG_SCHEDULE].sched = sc_define(name, 0);
    return decl != NULL && args[MOTION_MPU6500_ARG_SCHEDULE].sched != NULL &&
           decl->init(decl, name, args, test_alloc(*decl->storage_size)) == 0;
}

static float mpu6x00_test_output(
    const char *name)
{
    lk_type_t type;
    const float *value = lk_find(name, &type);

    return (value != NULL && type == LK_TYPE_FLOAT) ? *value : NAN;
}

/**
 * Waits for the first sample, at most 5 s
 */
static bool mpu6x00_test_wait(
    const char *output)
{
    int i;

    for (i = 0; i < 500 && mpu6x00_test_output(output) == 0.0f; i++) {
        rtos_delay(rtos_ms_to_ticks(10));
    }
    return mpu6x00_test_output(output) != 0.0f;
}

/* The scales are those of both chips: 4096 LSB/g and 16.4 LSB/(°/s), 32768 LSB for 2000 °/s */
static enum greatest_test_res mpu6x00_test_motion(
    const char *name)
{
    static const struct {
        const char *output;
        float value;
    } expected[] = {
        {"accel_x", 9.80665f},
        {"accel_y", -9.80665f},
        {"accel_z", -8 * 9.80665f},
        {"gyro_x", 0.174700f},
        {"gyro_y", -0.174700f},
        {"gyro_z", 34.905520f},
    };
    char link[32];
    unsigned int i;

    for (i = 0; i < sizeof(expected) / sizeof(expected[0]); i++) {
        snprintf(link, sizeof(link), "%s.%s", name, expected[i].output);
        ASSERT_IN_RANGE(expected[i].value, mpu6x00_test_output(link), 1e-4f);
    }
    PASS();
}

/* An MPU-9250, which carries an MPU-6500. 340 LSB: 1.02 °C above 21 °C */
TEST mpu6x00_test_6500(
    void)
{
    const mpu6x00_test_sensor_t *sensor = &mpu6x00_test_sensors[0];

    ASSERT(mpu6x00_test_create(&mpu6x00_test_sensors[0], "motion_mpu6500", "a", 0x71));
    ASSERT(mpu6x00_test_wait("a.accel_x"));
    CHECK_CALL(mpu6x00_test_motion("a"));
    ASSERT_IN_RANGE(22.0184f, mpu6x00_test_output("a.temperature"), 1e-3f);
    ASSERT_EQ(7, sensor->regs[26]);
    ASSERT(sensor->written[29]);
    ASSERT_FALSE(sensor->written[106]);
    ASSERT_FALSE(sensor->bad_transfer);
    PASS();
}

/*
 * The module of the MPU-6000 on a MPU-6500 does not configure it and gives no sample; then on its own chip. 340 LSB are
 * 1 °C above the 36.53 °C of the raw value 0
 */
TEST mpu6x00_test_6000(
    void)
{
    mpu6x00_test_sensor_t *sensor = &mpu6x00_test_sensors[1];

    ASSERT(mpu6x00_test_create(sensor, "motion_mpu6000", "b", 0x70));
    rtos_delay(rtos_ms_to_ticks(600));
    ASSERT_EQ(1, sensor->resets);
    ASSERT_FALSE(sensor->written[26]);
    ASSERT_FALSE(sensor->written[56]);
    ASSERT_EQ(0.0f, mpu6x00_test_output("b.accel_x"));

    sensor->who_am_i = 0x68;
    ASSERT(mpu6x00_test_wait("b.accel_x"));
    ASSERT_EQ(2, sensor->resets);
    CHECK_CALL(mpu6x00_test_motion("b"));
    ASSERT_IN_RANGE(37.5324f, mpu6x00_test_output("b.temperature"), 1e-3f);
    ASSERT_EQ(0x01, sensor->regs[107]);
    ASSERT_EQ(0x10, sensor->regs[106]);
    ASSERT_EQ(0, sensor->regs[26]);
    ASSERT(sensor->written[26]);
    ASSERT_FALSE(sensor->written[29]);
    ASSERT_FALSE(sensor->written[30]);
    ASSERT_FALSE(sensor->bad_transfer);
    PASS();
}

static volatile uint32_t mpu6x00_test_runs;

static void mpu6x00_test_count(
    model_time_t start,
    void *storage)
{
    mpu6x00_test_runs++;
}

/*
 * A failed transfer is no sample: the schedule does not run, and the outputs keep the last good values. Both go on with
 * the next good transfer. During the startup, it starts the startup again.
 */
TEST mpu6x00_test_failed_transfer(
    void)
{
    mpu6x00_test_sensor_t *sensor = &mpu6x00_test_sensors[2];
    char reason[IDENTITY_REASON_SIZE];
    sc_tap_t tap = {.run = mpu6x00_test_count};
    uint32_t runs;

    sensor->fail = true;
    ASSERT(mpu6x00_test_create(sensor, "motion_mpu6500", "c", 0x70));
    ASSERT_EQ(0, sc_start(reason));
    sc_add_tap(sc_get("c"), &tap);
    rtos_delay(rtos_ms_to_ticks(600));
    ASSERT_EQ(0.0f, mpu6x00_test_output("c.accel_x"));
    ASSERT_EQ(0, mpu6x00_test_runs);

    sensor->fail = false;
    ASSERT(mpu6x00_test_wait("c.accel_x"));
    rtos_delay(rtos_ms_to_ticks(50));
    ASSERT(mpu6x00_test_runs > 0);

    sensor->fail = true;
    /* A transfer that is under way ends first */
    rtos_delay(rtos_ms_to_ticks(20));
    runs = mpu6x00_test_runs;
    rtos_delay(rtos_ms_to_ticks(50));
    ASSERT_EQ(runs, mpu6x00_test_runs);
    CHECK_CALL(mpu6x00_test_motion("c"));

    sensor->fail = false;
    rtos_delay(rtos_ms_to_ticks(50));
    ASSERT(mpu6x00_test_runs > runs);
    sc_remove_tap(sc_get("c"), &tap);
    PASS();
}

SUITE(mpu6x00_suite)
{
    RUN_TEST(mpu6x00_test_6500);
    RUN_TEST(mpu6x00_test_6000);
    RUN_TEST(mpu6x00_test_failed_transfer);
}

GREATEST_MAIN_DEFS();

static void mpu6x00_test_task(
    void *storage)
{
    log_init();
    lk_init();
    RUN_SUITE(mpu6x00_suite);
    GREATEST_PRINT_REPORT();
    exit(greatest_all_passed() ? EXIT_SUCCESS : EXIT_FAILURE);
}

int main(
    int argc,
    char **argv)
{
    GREATEST_MAIN_BEGIN();

    rtos_init();
    sc_init();
    RTOS_TASK_SYSTEM(MAIN, NULL, mpu6x00_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
