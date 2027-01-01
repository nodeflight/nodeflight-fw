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
 * Runs the nodes for pins, servos, motors and a receiver in one schedule, on interfaces in memory that record what the
 * nodes send: nothing before the first run, in each run one command, and nothing after the schedule stops or after a
 * fault. The devices do not answer, or answer with anything. Counts the instructions of each run.
 */

#include "core/fault.h"
#include "core/identity.h"
#include "core/interface_types.h"
#include "core/link.h"
#include "core/model_time.h"
#include "core/module.h"
#include "core/param.h"
#include "core/scheduler.h"
#include "core/test/test_disk.h"
#include "core/test/test_interface.h"
#include "core/test/test_steps.h"
#include "integration/rtos.h"
#include "common/output/dshot_frame.h"
#include "common/output/dshot_md.h"
#include "common/output/servo_md.h"
#include "common/receiver/crsf_md.h"
#include "common/timer_pin/gpio_in_md.h"
#include "common/timer_pin/gpio_out_md.h"
#include "model_time_sim.h"

#include "greatest.h"
#include "integration/test/test_alloc.h"

#include <float.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DEVICE_NODES_TEST_PERIOD_TICKS 360
/* Instructions of a run: the longest one makes a frame of 16 bits and decodes an answer of 21, with about 1000 */
#define DEVICE_NODES_TEST_LIMIT 1500
/* The stop commands at the start of a motor output */
#define DEVICE_NODES_TEST_START_MS 3000

typedef struct device_nodes_test_pin_s {
    /* First, so the interface is the pin */
    if_gpio_t gpio;
    bool level;
    uint32_t sets;
} device_nodes_test_pin_t;

typedef struct device_nodes_test_pwm_s {
    /* First, so the interface is the output */
    if_pwm_t pwm;
    if_pwm_mode_t mode;
    /* Commands: bursts, or widths of a repeated pulse */
    uint32_t sent;
    uint32_t hold_low;
    /* What the device answers: a count of widths, 0 for nothing, or -1 */
    int answer_count;
    uint32_t answer[DSHOT_FRAME_ANSWER_BITS];
} device_nodes_test_pwm_t;

static int device_nodes_test_pin_configure(
    if_gpio_t *iface,
    const if_gpio_cf_t *config)
{
    return 0;
}

static void device_nodes_test_pin_set(
    if_gpio_t *iface,
    bool value)
{
    device_nodes_test_pin_t *pin = (device_nodes_test_pin_t *) iface;

    pin->level = value;
    pin->sets++;
}

static bool device_nodes_test_pin_get(
    if_gpio_t *iface)
{
    return ((device_nodes_test_pin_t *) iface)->level;
}

static int device_nodes_test_pwm_configure(
    if_pwm_t *iface,
    const if_pwm_cf_t *config)
{
    ((device_nodes_test_pwm_t *) iface)->mode = config->mode;
    return 0;
}

static uint32_t device_nodes_test_pwm_period(
    const if_pwm_t *iface)
{
    return DEVICE_NODES_TEST_PERIOD_TICKS;
}

static void device_nodes_test_pwm_width(
    if_pwm_t *iface,
    uint32_t width)
{
    ((device_nodes_test_pwm_t *) iface)->sent++;
}

static int device_nodes_test_pwm_send(
    if_pwm_t *iface,
    const uint32_t *widths,
    uint16_t count)
{
    ((device_nodes_test_pwm_t *) iface)->sent++;
    return 0;
}

static int device_nodes_test_pwm_receive(
    if_pwm_t *iface,
    uint32_t *widths,
    uint16_t count)
{
    device_nodes_test_pwm_t *output = (device_nodes_test_pwm_t *) iface;

    if (output->answer_count > 0) {
        memcpy(widths, output->answer, sizeof(uint32_t) * output->answer_count);
    }
    return output->answer_count;
}

static void device_nodes_test_pwm_hold_low(
    if_pwm_t *iface)
{
    ((device_nodes_test_pwm_t *) iface)->hold_low++;
}

static int device_nodes_test_serial_configure(
    if_serial_t *iface,
    const if_serial_cf_t *config)
{
    return 0;
}

/* A receiver that never sends, and never triggers the schedule of which it is the source: only the test does */
static int device_nodes_test_serial_read(
    if_serial_t *iface,
    uint8_t *dst,
    int dst_size,
    rtos_tick_t timeout)
{
    rtos_delay(RTOS_WAIT_FOREVER);
    return 0;
}

#define DEVICE_NODES_TEST_PIN                                 \
    {                                                         \
        .gpio =                                               \
            {                                                 \
                .configure = device_nodes_test_pin_configure, \
                .set_value = device_nodes_test_pin_set,       \
                .get_value = device_nodes_test_pin_get,       \
            },                                                \
    }

#define DEVICE_NODES_TEST_PWM                                     \
    {                                                             \
        .pwm =                                                    \
            {                                                     \
                .configure = device_nodes_test_pwm_configure,     \
                .get_period_ticks = device_nodes_test_pwm_period, \
                .set_width = device_nodes_test_pwm_width,         \
                .send = device_nodes_test_pwm_send,               \
                .receive = device_nodes_test_pwm_receive,         \
                .hold_low = device_nodes_test_pwm_hold_low,       \
            },                                                    \
    }

static device_nodes_test_pin_t device_nodes_test_input = DEVICE_NODES_TEST_PIN;
static device_nodes_test_pin_t device_nodes_test_output = DEVICE_NODES_TEST_PIN;
static device_nodes_test_pwm_t device_nodes_test_servo = DEVICE_NODES_TEST_PWM;
static device_nodes_test_pwm_t device_nodes_test_motor = DEVICE_NODES_TEST_PWM;
static device_nodes_test_pwm_t device_nodes_test_motor_bidir = DEVICE_NODES_TEST_PWM;

static sc_t *device_nodes_test_sched;
static sc_t *device_nodes_test_permit_sched;
static float *device_nodes_test_value;
static bool *device_nodes_test_on;

static test_steps_t device_nodes_test_steps[6];

/**
 * Creates a node, with the count of its instructions
 */
static bool device_nodes_test_create(
    test_steps_t *steps,
    const char *module,
    md_arg_t *args)
{
    int i;

    for (i = 0; i < md_get_decl_count(); i++) {
        const md_decl_t *decl = md_get_decl_by_id(i);

        if (strcmp(decl->name, module) == 0) {
            return decl->init(decl, decl->name, args, test_alloc(*decl->storage_size)) == 0 &&
                   test_steps_after(device_nodes_test_sched, steps, decl->name) == 0;
        }
    }
    return false;
}

static bool device_nodes_test_create_all(
    void)
{
    static const char config[] = "begin main 0.1\n"
                                 "sch q 3\n"
                                 "mod - sch_manual q 1000\n"
                                 "var value float 0.5\n"
                                 "var on bool true\n"
                                 "mod permit arming_from_bool q @on\n"
                                 "end main\n";
    static if_serial_t serial = {
        .configure = device_nodes_test_serial_configure,
        .rx_read = device_nodes_test_serial_read,
    };
    test_steps_t *steps = device_nodes_test_steps;
    md_arg_t args[8];

    if (test_disk_load(config, strlen(config)) < 0) {
        return false;
    }
    /* The receiver is its source, and comes last */
    device_nodes_test_sched = sc_define("s", 0);
    device_nodes_test_permit_sched = sc_get("q");
    device_nodes_test_value = (float *) param_get_value_ptr(param_get("value"));
    device_nodes_test_on = (bool *) param_get_value_ptr(param_get("on"));
    if (test_steps_start(device_nodes_test_sched) < 0) {
        return false;
    }

    memset(args, 0, sizeof(args));
    args[GPIO_IN_ARG_PIN].iface = test_if_handle(&device_nodes_test_input.gpio.header, PP_GPIO);
    args[GPIO_IN_ARG_SCHEDULE].sched = device_nodes_test_sched;
    args[GPIO_IN_ARG_PULL].name = "none";
    args[GPIO_IN_ARG_ACTIVE_LOW].const_bool = false;
    if (!device_nodes_test_create(steps++, "gpio_in", args)) {
        return false;
    }

    args[GPIO_OUT_ARG_PIN].iface = test_if_handle(&device_nodes_test_output.gpio.header, PP_GPIO);
    args[GPIO_OUT_ARG_SCHEDULE].sched = device_nodes_test_sched;
    args[GPIO_OUT_ARG_IN].name = "@on";
    args[GPIO_OUT_ARG_ACTIVE_LOW].const_bool = false;
    if (!device_nodes_test_create(steps++, "gpio_out", args)) {
        return false;
    }

    args[SERVO_ARG_PWM_OUT].iface = test_if_handle(&device_nodes_test_servo.pwm.header, PP_PWM);
    args[SERVO_ARG_SCHEDULE].sched = device_nodes_test_sched;
    args[SERVO_ARG_VALUE].name = "@value";
    if (!device_nodes_test_create(steps++, "servo", args)) {
        return false;
    }

    args[DSHOT_ARG_PWM].iface = test_if_handle(&device_nodes_test_motor.pwm.header, PP_PWM);
    args[DSHOT_ARG_SCHEDULE].sched = device_nodes_test_sched;
    args[DSHOT_ARG_THROTTLE].name = "@value";
    args[DSHOT_ARG_ARMED].name = "permit.out";
    args[DSHOT_ARG_RATE].const_int = 600;
    if (!device_nodes_test_create(steps++, "dshot", args)) {
        return false;
    }

    /* The arguments of dshot, then its own */
    args[DSHOT_DSHOT_BIDIR_ARG_PWM].iface = test_if_handle(&device_nodes_test_motor_bidir.pwm.header, PP_PWM);
    args[DSHOT_DSHOT_BIDIR_ARG_POLE_PAIRS].const_int = 7;
    if (!device_nodes_test_create(steps++, "dshot_bidir", args)) {
        return false;
    }

    args[CRSF_ARG_SERIAL].iface = test_if_handle(&serial.header, PP_SERIAL);
    args[CRSF_ARG_SCHEDULE].sched = device_nodes_test_sched;
    args[CRSF_ARG_FREQUENCY].const_int = 1000;
    return device_nodes_test_create(steps++, "crsf", args);
}

/**
 * Renews the permit, then runs the schedule once, 1 ms later in the model time
 */
static void device_nodes_test_run(
    void)
{
    model_time_set((model_time_t) {.us = model_time_now().us + 1000});
    sc_trigger(device_nodes_test_permit_sched);
    sc_trigger(device_nodes_test_sched);
    rtos_delay(1);
}

/*
 * Before the load, the pins belong to no node. Their level is then that of the board
 *
 * @verifies nffwcom-out-5@1
 */
TEST device_nodes_test_before(
    void)
{
    char reason[IDENTITY_REASON_SIZE];

    device_nodes_test_output.level = true;
    ASSERTm(identity_get_load_reason(), device_nodes_test_create_all());
    ASSERT_EQ(0, lk_connect(reason));
    ASSERT_EQ(0, sc_start(reason));
    rtos_delay(rtos_ms_to_ticks(20));
    ASSERT_FALSE(device_nodes_test_output.level);
    ASSERT_EQ(0, device_nodes_test_servo.sent);
    ASSERT_EQ(0, device_nodes_test_motor.sent);
    ASSERT_EQ(0, device_nodes_test_motor_bidir.sent);
    PASS();
}

/**
 * No answer, an error, and answers of each length with widths of all kinds
 *
 * @verifies nffwcom-dev-3@1
 */
TEST device_nodes_test_limit(
    void)
{
    static const float values[] = {0.5f, 0.0f, 1.0f, -FLT_MAX, FLT_MAX, INFINITY, -INFINITY, NAN};
    static const uint32_t widths[] = {288, 0, 1, 576, 864, 1439, UINT32_MAX};
    device_nodes_test_pwm_t *bidir = &device_nodes_test_motor_bidir;
    uint32_t random = 1;
    size_t i;
    int count;
    int bit;

    /* The stop commands first */
    device_nodes_test_run();
    model_time_set((model_time_t) {.us = model_time_now().us + DEVICE_NODES_TEST_START_MS * 1000});
    for (i = 0; i < sizeof(values) / sizeof(values[0]); i++) {
        *device_nodes_test_value = values[i];
        *device_nodes_test_on = i % 4 != 3;
        device_nodes_test_input.level = i % 2 != 0;
        for (count = -1; count <= DSHOT_FRAME_ANSWER_BITS; count++) {
            bidir->answer_count = count;
            for (bit = 0; bit < DSHOT_FRAME_ANSWER_BITS; bit++) {
                random = random * 1664525 + 1013904223;
                /* One width for all bits at first, which the node decodes to the end */
                bidir->answer[bit] =
                    widths[(i == 0) ? 0 : (random >> 16) % ((i < 4) ? 2 : sizeof(widths) / sizeof(widths[0]))];
            }
            device_nodes_test_run();
        }
    }
    *device_nodes_test_value = 0.5f;
    *device_nodes_test_on = true;
    bidir->answer_count = 0;

    for (i = 0; i < sizeof(device_nodes_test_steps) / sizeof(device_nodes_test_steps[0]); i++) {
        const test_steps_t *steps = &device_nodes_test_steps[i];

        ASSERT_GTm(steps->name, steps->min, 10);
        ASSERT_LTm(steps->name, steps->max, DEVICE_NODES_TEST_LIMIT);
    }
    PASS();
}

/**
 * A frame for each run, and none while the schedule stands still, for longer than a permit is valid
 *
 * @verifies nffwcom-out-2@1
 */
TEST device_nodes_test_commands(
    void)
{
    uint32_t motor = device_nodes_test_motor.sent;
    uint32_t motor_bidir = device_nodes_test_motor_bidir.sent;
    int i;

    for (i = 1; i <= 20; i++) {
        device_nodes_test_run();
        ASSERT_EQ(motor + i, device_nodes_test_motor.sent);
        ASSERT_EQ(motor_bidir + i, device_nodes_test_motor_bidir.sent);
    }
    for (i = 0; i < 20; i++) {
        model_time_set((model_time_t) {.us = model_time_now().us + 100000});
        sc_trigger(device_nodes_test_permit_sched);
        rtos_delay(rtos_ms_to_ticks(1));
    }
    ASSERT_EQ(motor + 20, device_nodes_test_motor.sent);
    ASSERT_EQ(motor_bidir + 20, device_nodes_test_motor_bidir.sent);
    PASS();
}

/**
 * The platform stops all schedules and calls the handlers. A motor output sends bursts, which end themselves; the
 * driver of a servo repeats its pulse until the handler ends it
 *
 * @verifies nffwcom-out-7@1
 */
TEST device_nodes_test_safe_state(
    void)
{
    uint32_t motor = device_nodes_test_motor.sent;
    uint32_t motor_bidir = device_nodes_test_motor_bidir.sent;
    uint32_t servo = device_nodes_test_servo.sent;
    uint32_t sets = device_nodes_test_output.sets;

    ASSERT(device_nodes_test_output.level);
    ASSERT_EQ(PWM_MODE_BURST, device_nodes_test_motor.mode);
    ASSERT_EQ(PWM_MODE_BURST_CAPTURE, device_nodes_test_motor_bidir.mode);
    ASSERT_EQ(PWM_MODE_CYCLIC, device_nodes_test_servo.mode);
    ASSERT_EQ(0, device_nodes_test_servo.hold_low);

    fault_run_handlers();
    ASSERT_EQ(1, device_nodes_test_servo.hold_low);
    ASSERT_EQ(servo, device_nodes_test_servo.sent);
    ASSERT_EQ(motor, device_nodes_test_motor.sent);
    ASSERT_EQ(motor_bidir, device_nodes_test_motor_bidir.sent);
    ASSERT_EQ(sets, device_nodes_test_output.sets);
    PASS();
}

/* In this order, on the same nodes */
SUITE(device_nodes_suite)
{
    RUN_TEST(device_nodes_test_before);
    RUN_TEST(device_nodes_test_limit);
    RUN_TEST(device_nodes_test_commands);
    RUN_TEST(device_nodes_test_safe_state);
}

GREATEST_MAIN_DEFS();

static void device_nodes_test_task(
    void *storage)
{
    model_time_simulate();
    if (!test_disk_start()) {
        fprintf(stderr, "[test error]: Cannot set up\n");
        exit(EXIT_FAILURE);
    }
    RUN_SUITE(device_nodes_suite);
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
    RTOS_TASK_SYSTEM(MAIN, NULL, device_nodes_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
