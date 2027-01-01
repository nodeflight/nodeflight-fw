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
 * interfaces, with a sample and an interrupt at each tick once it has its setup.
 *
 * The model time follows the ticks: with the time of the host, a permit expires while the computer lets the tasks wait.
 *
 * @program-verifies nffwcom-sen-3@1
 */

#include "core/identity.h"
#include "core/interface_types.h"
#include "core/link.h"
#include "core/log.h"
#include "core/model_time.h"
#include "core/module.h"
#include "core/param.h"
#include "core/scheduler.h"
#include "core/test/test_disk.h"
#include "core/test/test_fault.h"
#include "core/test/test_interface.h"
#include "integration/heap.h"
#include "integration/rtos.h"
#include "lib/arming.h"
#include "common/sensor/motion_mpu6000_md.h"
#include "common/sensor/motion_mpu6500_md.h"
#include "model_time_sim.h"

#include "greatest.h"
#include "integration/test/test_alloc.h"

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MPU6X00_TEST_REGS 128

typedef struct mpu6x00_test_sensor_s {
    /* First, so the interface is the sensor */
    if_spi_t spi;
    if_gpio_t cs;
    if_gpio_t irq;
    /* Set by mpu6x00_test_register() */
    if_handle_t spi_handle;
    if_handle_t cs_handle;
    if_handle_t irq_handle;
    /* Of the module, or NULL to allocate it */
    void *storage;

    uint32_t baud_rate;
    uint8_t cs_hold_us;
    volatile uint8_t who_am_i;
    uint8_t regs[MPU6X00_TEST_REGS];
    /* The registers written since the reset */
    bool written[MPU6X00_TEST_REGS];
    /* A transfer that a chip does not allow: a write or a register other than a data register above 1 MHz */
    volatile bool bad_transfer;
    /* A transfer that leaves the chip selected, or startup clocks without the hold time */
    volatile bool bad_select;
    /* Each transfer fails, and leaves other bytes in the rx buffer */
    volatile bool fail;
    /* The next read of a sample fails, once */
    volatile bool fail_once;
    /* Reads of a sample that gave its data */
    volatile uint32_t samples;
    volatile uint32_t resets;
    /* Each value of a sample is the number of the sample, from 1 */
    bool numbered;
    /* Samples without an interrupt */
    volatile bool silent;
    /* A sample waits to be read, and holds the interrupt pin low */
    volatile bool pending;
    if_gpio_cf_t irq_config;
    /* The interrupt line belongs to another pin */
    bool busy_line;
    volatile uint32_t transfers;
    /* The interrupt has no task, or a transfer came before the end of the init */
    bool early;
    /* Counts the runs of the schedule of the module. Here, since a test that fails leaves it at the schedule */
    sc_tap_t tap;
    volatile uint32_t runs;
} mpu6x00_test_sensor_t;

/* Longest wait for an event */
#define MPU6X00_TEST_LIMIT_TICKS 10000

#define MPU6X00_TEST_SENSORS 10

/* Longer than the time that the task gives the supply before the first transfer */
#define MPU6X00_TEST_EARLY_MS 150

static mpu6x00_test_sensor_t mpu6x00_test_sensors[MPU6X00_TEST_SENSORS];

/* Interrupts at the data rate, active low and held until a read */
static bool mpu6x00_test_is_set_up(
    const mpu6x00_test_sensor_t *sensor)
{
    return sensor->regs[55] == 0xb0 && sensor->regs[56] == 0x01;
}

/* The level at rest is low in a chip without its setup: active high */
static bool mpu6x00_test_pin(
    const mpu6x00_test_sensor_t *sensor)
{
    return mpu6x00_test_is_set_up(sensor) && !sensor->pending;
}

static void mpu6x00_test_edge(
    const mpu6x00_test_sensor_t *sensor)
{
    const rtos_event_t *event = &sensor->irq_config.u.in_edge.event;

    /* As the interrupt of the driver does, but from a task */
    rtos_task_notify(event->task, RTOS_NOTIFY_EVENT, event->bits);
}

/**
 * Resets the chip as a dip of its supply does: all registers are 0, and the pin goes to low
 */
static void mpu6x00_test_reset(
    mpu6x00_test_sensor_t *sensor)
{
    bool high = mpu6x00_test_pin(sensor);

    memset(sensor->regs, 0, sizeof(sensor->regs));
    memset(sensor->written, 0, sizeof(sensor->written));
    sensor->pending = false;
    if (high) {
        mpu6x00_test_edge(sensor);
    }
}

/* As the tasks of the modules, the highest one: a sample comes at each tick, before their timeout of 2 ticks */
#define MPU6X00_TEST_CHIP_PRIORITY    SYS_ALLOCATION_SENSOR_PRIORITY
#define MPU6X00_TEST_CHIP_STACK_WORDS 1024

static void mpu6x00_test_chip_task(
    void *storage)
{
    mpu6x00_test_sensor_t *sensor;

    for (;;) {
        rtos_delay(1);
        model_time_set((model_time_t) {.us = rtos_tick_count() * (UINT64_C(1000000) / rtos_ms_to_ticks(1000))});
        for (sensor = mpu6x00_test_sensors; sensor < &mpu6x00_test_sensors[MPU6X00_TEST_SENSORS]; sensor++) {
            if (mpu6x00_test_is_set_up(sensor) && !sensor->silent && !sensor->pending) {
                sensor->pending = true;
                mpu6x00_test_edge(sensor);
            }
        }
    }
}

static int mpu6x00_test_spi_configure(
    if_spi_t *iface,
    const if_spi_cf_t *config)
{
    mpu6x00_test_sensor_t *sensor = (mpu6x00_test_sensor_t *) iface;

    sensor->baud_rate = config->max_baud_rate;
    sensor->cs_hold_us = config->cs_hold_us;
    return if_gpio_get(config->cs) == &sensor->cs ? 0 : -1;
}

static uint8_t mpu6x00_test_read(
    const mpu6x00_test_sensor_t *sensor,
    int reg)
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

    if (reg == 117) {
        return sensor->who_am_i;
    }
    if (reg >= 59 && reg < 59 + (int) sizeof(data)) {
        if (sensor->numbered) {
            uint16_t number = sensor->samples + 1;

            return (reg - 59) % 2 == 0 ? number >> 8 : number & 0xff;
        }
        /* Without the setup other values than with it */
        return mpu6x00_test_is_set_up(sensor) ? data[reg - 59] : 0x22;
    }
    return sensor->regs[reg];
}

static int mpu6x00_test_spi_transfer(
    if_spi_t *iface,
    const uint8_t *tx_buf,
    uint8_t *rx_buf,
    int length,
    if_spi_cs_t cs)
{
    mpu6x00_test_sensor_t *sensor = (mpu6x00_test_sensor_t *) iface;
    uint8_t reg = tx_buf[0] & 0x7f;
    int i;

    sensor->transfers++;
    if (cs != SPI_CS_RELEASE || (sensor->baud_rate <= 1000000 && sensor->cs_hold_us == 0)) {
        sensor->bad_select = true;
    }
    if (sensor->baud_rate > 1000000 && !(tx_buf[0] & 0x80 && reg >= 58 && reg + length - 2 <= 72)) {
        sensor->bad_transfer = true;
    }
    if (sensor->fail || (sensor->fail_once && reg >= 58 && length > 2)) {
        sensor->fail_once = false;
        memset(rx_buf, 0x55, length);
        return -1;
    }
    memset(rx_buf, 0, length);
    if (tx_buf[0] & 0x80) {
        for (i = 1; i < length; i++) {
            rx_buf[i] = mpu6x00_test_read(sensor, reg + i - 1);
        }
        sensor->pending = false;
        sensor->samples += length > 2;
    } else if (reg == 107 && tx_buf[1] & 0x80) {
        mpu6x00_test_reset(sensor);
        sensor->resets++;
    } else {
        sensor->regs[reg] = tx_buf[1];
        sensor->written[reg] = true;
    }
    return 0;
}

static mpu6x00_test_sensor_t *mpu6x00_test_of_irq(
    if_gpio_t *iface)
{
    return (mpu6x00_test_sensor_t *) ((char *) iface - offsetof(mpu6x00_test_sensor_t, irq));
}

static int mpu6x00_test_irq_configure(
    if_gpio_t *iface,
    const if_gpio_cf_t *config)
{
    mpu6x00_test_sensor_t *sensor = mpu6x00_test_of_irq(iface);

    sensor->irq_config = *config;
    /* The task waits for the end of the init: an edge of a chip that runs already starts nothing */
    if (config->u.in_edge.event.task != NULL) {
        mpu6x00_test_edge(sensor);
        rtos_delay(rtos_ms_to_ticks(MPU6X00_TEST_EARLY_MS));
        sensor->early |= sensor->transfers != 0;
    } else {
        sensor->early = true;
    }
    return sensor->busy_line ? -1 : 0;
}

static bool mpu6x00_test_gpio_get(
    if_gpio_t *iface)
{
    return mpu6x00_test_pin(mpu6x00_test_of_irq(iface));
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

/* Once per sensor */
static void mpu6x00_test_register(
    mpu6x00_test_sensor_t *sensor)
{
    if (sensor->spi_handle.index == 0) {
        sensor->spi_handle = test_if_handle(&sensor->spi.header, PP_SPI);
        sensor->cs_handle = test_if_handle(&sensor->cs.header, PP_GPIO);
        sensor->irq_handle = test_if_handle(&sensor->irq.header, PP_GPIO);
    }
}

/**
 * Creates an instance of the module on a sensor, and its schedule unless it exists, both named name
 */
static bool mpu6x00_test_create(
    mpu6x00_test_sensor_t *sensor,
    const char *module,
    const char *name,
    uint8_t who_am_i)
{
    static const if_gpio_t irq = {
        .configure = mpu6x00_test_irq_configure,
        .get_value = mpu6x00_test_gpio_get,
    };
    const md_decl_t *decl = mpu6x00_test_decl(module);
    sc_t *sched = sc_get(name);
    md_arg_t args[4];

    _Static_assert(
        (int) MOTION_MPU6500_ARG_SPI == (int) MOTION_MPU6000_ARG_SPI &&
            (int) MOTION_MPU6500_ARG_SCHEDULE == (int) MOTION_MPU6000_ARG_SCHEDULE,
        "the arguments of both modules have the same order");
    sensor->spi.configure = mpu6x00_test_spi_configure;
    sensor->spi.transfer = mpu6x00_test_spi_transfer;
    sensor->irq = irq;
    sensor->who_am_i = who_am_i;

    mpu6x00_test_register(sensor);
    args[MOTION_MPU6500_ARG_SPI].iface = sensor->spi_handle;
    args[MOTION_MPU6500_ARG_CS].iface = sensor->cs_handle;
    args[MOTION_MPU6500_ARG_INT].iface = sensor->irq_handle;
    args[MOTION_MPU6500_ARG_SCHEDULE].sched = sched != NULL ? sched : sc_define(name, 0);
    return decl != NULL && args[MOTION_MPU6500_ARG_SCHEDULE].sched != NULL &&
           decl->init(decl, name, args, sensor->storage != NULL ? sensor->storage : test_alloc(*decl->storage_size)) ==
               0;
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
    ASSERT_FALSE(sensor->bad_select);
    ASSERT_FALSE(sensor->early);
    PASS();
}

/**
 * No chip at the start, which reads as 0xff, then a MPU-6500: the module of the MPU-6000 does not configure it and
 * gives no sample. Then its own chip. 340 LSB are 1 °C above the 36.53 °C of the raw value 0
 *
 * @verifies nffwcom-dev-4@1
 */
TEST mpu6x00_test_6000(
    void)
{
    mpu6x00_test_sensor_t *sensor = &mpu6x00_test_sensors[1];

    ASSERT(mpu6x00_test_create(sensor, "motion_mpu6000", "b", 0xff));
    rtos_delay(rtos_ms_to_ticks(600));
    ASSERT_EQ(1, sensor->resets);
    ASSERT_FALSE(sensor->written[56]);
    sensor->who_am_i = 0x70;
    rtos_delay(rtos_ms_to_ticks(1200));
    ASSERT_EQ(2, sensor->resets);
    ASSERT_FALSE(sensor->written[26]);
    ASSERT_FALSE(sensor->written[56]);
    ASSERT_EQ(0.0f, mpu6x00_test_output("b.accel_x"));

    sensor->who_am_i = 0x68;
    ASSERT(mpu6x00_test_wait("b.accel_x"));
    ASSERT_EQ(3, sensor->resets);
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

static void mpu6x00_test_count(
    model_time_t start,
    void *storage)
{
    mpu6x00_test_sensor_t *sensor = storage;

    sensor->runs++;
}

/**
 * Counts the runs of a schedule in sensor->runs
 */
static void mpu6x00_test_add_count(
    mpu6x00_test_sensor_t *sensor,
    const char *name)
{
    sensor->tap = (sc_tap_t) {.run = mpu6x00_test_count, .storage = sensor};
    sc_add_tap(sc_get(name), &sensor->tap);
}

/* More than are under way when a test changes something, so at least one run follows with the change */
#define MPU6X00_TEST_NEW_RUNS 5

/**
 * Waits for MPU6X00_TEST_NEW_RUNS more runs, at most 5 s
 */
static bool mpu6x00_test_wait_runs(
    const mpu6x00_test_sensor_t *sensor)
{
    uint32_t runs = sensor->runs;
    int i;

    for (i = 0; i < 5000 && sensor->runs - runs < MPU6X00_TEST_NEW_RUNS; i++) {
        rtos_delay(rtos_ms_to_ticks(1));
    }
    return sensor->runs - runs >= MPU6X00_TEST_NEW_RUNS;
}

/**
 * Takes the good reads of a sample and the runs at one time: the driver and the schedule are above this task, so a read
 * and its run both end before it goes on
 */
static void mpu6x00_test_count_pair(
    const mpu6x00_test_sensor_t *sensor,
    uint32_t *samples,
    uint32_t *runs)
{
    do {
        *samples = sensor->samples;
        *runs = sensor->runs;
    } while (*samples != sensor->samples);
}

/**
 * A failed transfer is no sample: the schedule does not run, and the outputs keep the last good values. Both go on with
 * the next good transfer. During the startup, it starts the startup again.
 *
 * @verifies nffwcom-sen-1@1
 * @verifies nffwcom-dev-7@1
 */
TEST mpu6x00_test_failed_transfer(
    void)
{
    mpu6x00_test_sensor_t *sensor = &mpu6x00_test_sensors[2];
    char reason[IDENTITY_REASON_SIZE];
    uint32_t samples;
    uint32_t samples_after;
    uint32_t runs;
    uint32_t runs_after;
    uint32_t failed;
    int i;

    sensor->fail = true;
    ASSERT(mpu6x00_test_create(sensor, "motion_mpu6500", "c", 0x70));
    ASSERT_EQ(0, sc_start(reason));
    mpu6x00_test_add_count(sensor, "c");
    rtos_delay(rtos_ms_to_ticks(600));
    ASSERT_EQ(0.0f, mpu6x00_test_output("c.accel_x"));
    ASSERT_EQ(0, sensor->runs);
    /* The failed start counts once, not at each attempt, and not as a failed sample */
    ASSERT_EQ(1, fault_monitor_test_count("sensor.start", "c"));
    ASSERT_EQ(0, fault_monitor_test_count("sensor.spi", "c"));

    sensor->fail = false;
    ASSERT(mpu6x00_test_wait("c.accel_x"));
    ASSERT(mpu6x00_test_wait_runs(sensor));

    sensor->fail = true;
    /* A transfer that is under way ends first */
    rtos_delay(rtos_ms_to_ticks(20));
    runs = sensor->runs;
    rtos_delay(rtos_ms_to_ticks(50));
    ASSERT_EQ(runs, sensor->runs);
    CHECK_CALL(mpu6x00_test_motion("c"));

    sensor->fail = false;
    ASSERT(mpu6x00_test_wait_runs(sensor));

    /*
     * One transfer fails between good ones: no run for it. The next read releases the interrupt pin, and the driver
     * drops its sample, so there are fewer runs than good reads. A late tick of the host drops further samples.
     */
    mpu6x00_test_count_pair(sensor, &samples, &runs);
    failed = fault_monitor_test_count("sensor.spi", "c");
    ASSERT_GT(failed, 0);
    sensor->fail_once = true;
    for (i = 0; i < MPU6X00_TEST_LIMIT_TICKS && (sensor->fail_once || sensor->runs - runs <= 10); i++) {
        rtos_delay(1);
    }
    ASSERT_FALSE(sensor->fail_once);
    ASSERT_EQ(failed + 1, fault_monitor_test_count("sensor.spi", "c"));
    mpu6x00_test_count_pair(sensor, &samples_after, &runs_after);
    ASSERT_GT(runs_after - runs, 10);
    ASSERT_LT(runs_after - runs, samples_after - samples);
    CHECK_CALL(mpu6x00_test_motion("c"));
    PASS();
}

/**
 * Waits until the module has started the chip once more after a number of resets, and samples of it have come
 */
static bool mpu6x00_test_wait_restart(
    const mpu6x00_test_sensor_t *sensor,
    uint32_t resets)
{
    int i;

    for (i = 0; i < 500 && (sensor->resets == resets || !mpu6x00_test_is_set_up(sensor)); i++) {
        rtos_delay(rtos_ms_to_ticks(10));
    }
    return mpu6x00_test_wait_runs(sensor) && sensor->resets == resets + 1;
}

/**
 * A chip that loses its setup: the module stops the schedule and starts the chip again. The gate in a schedule that
 * follows then needs the whole sequence, also with both switches still on
 *
 * @verifies nffwcom-sen-2@1
 */
TEST mpu6x00_test_reset_chip(
    void)
{
    mpu6x00_test_sensor_t *sensor = &mpu6x00_test_sensors[3];
    static const char config[] = "begin g 0.1\n"
                                 "var g_pre bool false\n"
                                 "var g_arm bool false\n"
                                 "var g_ok bool true\n"
                                 "sch g 1\n"
                                 "mod - sch_decim d g 1\n"
                                 "mod g arming_gate g @g_pre @g_arm @g_ok @g_ok\n"
                                 "end g\n";
    const arming_permit_t *permit;
    const float *accel;
    lk_type_t type;
    bool *pre_arm;
    bool *arm;
    uint32_t runs;

    ASSERT(mpu6x00_test_create(sensor, "motion_mpu6000", "d", 0x68));
    /* The load removes the links of the sensor */
    accel = lk_find("d.accel_x", &type);
    ASSERT(accel != NULL && type == LK_TYPE_FLOAT);
    ASSERT_EQ(0, test_disk_load(config, strlen(config)));
    permit = lk_find("g.out", &type);
    ASSERT(permit != NULL && type == LK_TYPE_ARMING);
    pre_arm = (bool *) param_get_value_ptr(param_get("g_pre"));
    arm = (bool *) param_get_value_ptr(param_get("g_arm"));
    mpu6x00_test_add_count(sensor, "d");
    ASSERT(mpu6x00_test_wait_restart(sensor, 0));
    *pre_arm = true;
    ASSERT(mpu6x00_test_wait_runs(sensor));
    *arm = true;
    ASSERT(mpu6x00_test_wait_runs(sensor));
    ASSERT(arming_is_valid(permit));

    mpu6x00_test_reset(sensor);
    /* Of the edge of the reset at most one run */
    rtos_delay(rtos_ms_to_ticks(10));
    runs = sensor->runs;
    rtos_delay(rtos_ms_to_ticks(ARMING_LIFETIME_MS));
    ASSERT_EQ(runs, sensor->runs);
    ASSERT_FALSE(arming_is_valid(permit));

    ASSERT(mpu6x00_test_wait_restart(sensor, 1));
    ASSERT_IN_RANGE(9.80665f, *accel, 1e-4f);
    ASSERT_FALSE(sensor->bad_transfer);
    ASSERT_FALSE(arming_is_valid(permit));
    *pre_arm = false;
    *arm = false;
    ASSERT(mpu6x00_test_wait_runs(sensor));
    ASSERT_FALSE(arming_is_valid(permit));
    *pre_arm = true;
    ASSERT(mpu6x00_test_wait_runs(sensor));
    *arm = true;
    ASSERT(mpu6x00_test_wait_runs(sensor));
    ASSERT(arming_is_valid(permit));
    PASS();
}

/**
 * A chip that stops its interrupts with the pin high. The restart finds no interrupt either, until the chip gives them
 * again
 *
 * @verifies nffwcom-sen-2@1
 * @verifies nffwcom-dev-7@1
 */
TEST mpu6x00_test_no_interrupt(
    void)
{
    mpu6x00_test_sensor_t *sensor = &mpu6x00_test_sensors[4];
    char reason[IDENTITY_REASON_SIZE];
    uint32_t runs;
    uint32_t stopped;

    ASSERT(mpu6x00_test_create(sensor, "motion_mpu6500", "e", 0x70));
    ASSERT_EQ(0, sc_start(reason));
    mpu6x00_test_add_count(sensor, "e");
    ASSERT(mpu6x00_test_wait("e.accel_x"));

    stopped = fault_monitor_test_count("sensor.stopped", "e");
    ASSERT_LT(stopped, 10);
    sensor->silent = true;
    rtos_delay(rtos_ms_to_ticks(10));
    runs = sensor->runs;
    rtos_delay(rtos_ms_to_ticks(700));
    ASSERT_EQ(runs, sensor->runs);
    ASSERT_EQ(2, sensor->resets);
    ASSERT_GT(fault_monitor_test_count("sensor.stopped", "e"), stopped);

    sensor->silent = false;
    ASSERT(mpu6x00_test_wait_restart(sensor, 2));
    CHECK_CALL(mpu6x00_test_motion("e"));
    PASS();
}

typedef struct mpu6x00_test_compare_s {
    const mpu6x00_test_sensor_t *sensor;
    const float *accel[3];
    const float *gyro[3];
    volatile uint32_t runs;
    /* Runs with an output of another sample than the last one */
    volatile uint32_t mixed;
} mpu6x00_test_compare_t;

static void mpu6x00_test_compare_run(
    model_time_t start,
    void *storage)
{
    mpu6x00_test_compare_t *compare = storage;
    bool mixed = false;
    int16_t number;
    int i;

    /* No sample in between */
    rtos_critical_enter();
    number = (int16_t) compare->sensor->samples;
    for (i = 0; i < 3; i++) {
        mixed |= lrintf(*compare->accel[i] / 9.80665f * 4096) != number;
        mixed |= lrintf(*compare->gyro[i] / 0.0174532925f * 16.384f) != number;
    }
    rtos_critical_exit();
    compare->mixed += mixed;
    compare->runs++;
}

/**
 * Each run sees all outputs of the sample that started it
 *
 * @verifies nffwcom-src-2@1
 */
TEST mpu6x00_test_sample(
    void)
{
    static const char *const axes[3] = {"x", "y", "z"};
    mpu6x00_test_sensor_t *sensor = &mpu6x00_test_sensors[9];
    mpu6x00_test_compare_t compare = {.sensor = sensor};
    sc_tap_t tap = {.run = mpu6x00_test_compare_run, .storage = &compare};
    char reason[IDENTITY_REASON_SIZE];
    char link[16];
    lk_type_t type;
    int i;

    sensor->numbered = true;
    ASSERT(mpu6x00_test_create(sensor, "motion_mpu6500", "num", 0x70));
    for (i = 0; i < 3; i++) {
        snprintf(link, sizeof(link), "num.accel_%s", axes[i]);
        compare.accel[i] = lk_find(link, &type);
        snprintf(link, sizeof(link), "num.gyro_%s", axes[i]);
        compare.gyro[i] = lk_find(link, &type);
        ASSERT(compare.accel[i] != NULL && compare.gyro[i] != NULL);
    }
    /* From the first run on */
    sc_add_tap(sc_get("num"), &tap);
    ASSERT_EQ(0, sc_start(reason));
    for (i = 0; i < MPU6X00_TEST_LIMIT_TICKS && compare.runs < 200; i++) {
        rtos_delay(1);
    }
    sc_remove_tap(sc_get("num"), &tap);
    ASSERT_GTE(compare.runs, 200);
    ASSERT_EQ(0, compare.mixed);
    PASS();
}

typedef struct mpu6x00_test_preempt_s {
    mpu6x00_test_sensor_t *sensor;
    volatile uint32_t runs;
    /* Runs in which the module read the sample */
    volatile uint32_t reads;
} mpu6x00_test_preempt_t;

/* Each read triggers the next run, so without an end, the test task would not run again */
#define MPU6X00_TEST_PREEMPT_RUNS 20

/* A sample during the run of a schedule */
static void mpu6x00_test_preempt_run(
    model_time_t start,
    void *storage)
{
    mpu6x00_test_preempt_t *preempt = storage;
    uint32_t transfers = preempt->sensor->transfers;

    if (preempt->runs < MPU6X00_TEST_PREEMPT_RUNS) {
        preempt->sensor->pending = true;
        mpu6x00_test_edge(preempt->sensor);
        preempt->reads += preempt->sensor->transfers != transfers;
        preempt->runs++;
    }
}

/*
 * The module interrupts a run of the highest schedule level to read a sample. Not each time on a loaded host: the
 * module starts a chip again that is late
 */
TEST mpu6x00_test_preempt(
    void)
{
    mpu6x00_test_sensor_t *sensor = &mpu6x00_test_sensors[8];
    mpu6x00_test_preempt_t preempt = {.sensor = sensor};
    sc_tap_t tap = {.run = mpu6x00_test_preempt_run, .storage = &preempt};
    char reason[IDENTITY_REASON_SIZE];
    int i;

    ASSERT(sc_define("m", SYS_ALLOCATION_SC_PRIORITY_COUNT - 1) != NULL);
    ASSERT(mpu6x00_test_create(sensor, "motion_mpu6500", "m", 0x70));
    ASSERT_EQ(0, sc_start(reason));
    ASSERT(mpu6x00_test_wait("m.accel_x"));
    sc_add_tap(sc_get("m"), &tap);
    for (i = 0; i < 500 && preempt.runs < MPU6X00_TEST_PREEMPT_RUNS; i++) {
        rtos_delay(rtos_ms_to_ticks(10));
    }
    sc_remove_tap(sc_get("m"), &tap);
    ASSERT_EQ(MPU6X00_TEST_PREEMPT_RUNS, preempt.runs);
    ASSERT_GTE(preempt.reads, MPU6X00_TEST_PREEMPT_RUNS / 2);
    PASS();
}

/* The init fails, and the task that exists by then does not use the bus */
TEST mpu6x00_test_busy_line(
    void)
{
    mpu6x00_test_sensor_t *sensor = &mpu6x00_test_sensors[5];

    sensor->busy_line = true;
    ASSERT_FALSE(mpu6x00_test_create(sensor, "motion_mpu6500", "f", 0x70));
    ASSERT_FALSE(sensor->early);
    rtos_delay(rtos_ms_to_ticks(MPU6X00_TEST_EARLY_MS));
    ASSERT_EQ(0, sensor->transfers);
    PASS();
}

/**
 * Allocates what is not of the init: the schedule, the handles and the storage
 */
static void mpu6x00_test_prepare(
    mpu6x00_test_sensor_t *sensor,
    const char *name)
{
    sc_define(name, 0);
    mpu6x00_test_register(sensor);
    sensor->storage = test_alloc(*mpu6x00_test_decl("motion_mpu6500")->storage_size);
}

/* No room for the last allocation, the control block of the task: the init fails before the interrupt has a task */
TEST mpu6x00_test_full_heap(
    void)
{
    mpu6x00_test_sensor_t *sensor = &mpu6x00_test_sensors[7];
    uint32_t used;

    mpu6x00_test_prepare(&mpu6x00_test_sensors[6], "k");
    mpu6x00_test_prepare(sensor, "l");
    used = heap_get_usage();
    ASSERT(mpu6x00_test_create(&mpu6x00_test_sensors[6], "motion_mpu6500", "k", 0x70));
    used = heap_get_usage() - used;

    ASSERT(heap_alloc(heap_get_size() - heap_get_usage() - used + sizeof(StaticTask_t) / 2) != NULL);
    ASSERT_FALSE(mpu6x00_test_create(sensor, "motion_mpu6500", "l", 0x70));
    /* The init came as far as the task */
    ASSERT(isfinite(mpu6x00_test_output("l.accel_x")));
    ASSERT_EQ(NULL, sensor->irq_config.u.in_edge.event.task);
    rtos_delay(rtos_ms_to_ticks(MPU6X00_TEST_EARLY_MS));
    ASSERT_EQ(0, sensor->transfers);
    PASS();
}

SUITE(mpu6x00_suite)
{
    RUN_TEST(mpu6x00_test_6500);
    RUN_TEST(mpu6x00_test_6000);
    RUN_TEST(mpu6x00_test_failed_transfer);
    RUN_TEST(mpu6x00_test_reset_chip);
    RUN_TEST(mpu6x00_test_no_interrupt);
    RUN_TEST(mpu6x00_test_sample);
    RUN_TEST(mpu6x00_test_preempt);
    RUN_TEST(mpu6x00_test_busy_line);
    /* Last, as it leaves no memory */
    RUN_TEST(mpu6x00_test_full_heap);
}

GREATEST_MAIN_DEFS();

static void mpu6x00_test_task(
    void *storage)
{
    static RTOS_TASK_MEMORY(MPU6X00_TEST_CHIP_STACK_WORDS) chip_memory;

    lk_init();
    model_time_simulate();
    if (!test_disk_start()) {
        fprintf(stderr, "[test error]: Cannot create disk\n");
        exit(EXIT_FAILURE);
    }
    rtos_task_create_system(
        NULL,
        &chip_memory.tcb,
        chip_memory.stack,
        mpu6x00_test_chip_task,
        NULL,
        "chip",
        MPU6X00_TEST_CHIP_STACK_WORDS,
        MPU6X00_TEST_CHIP_PRIORITY);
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
