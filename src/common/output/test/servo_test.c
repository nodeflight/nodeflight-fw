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
 * Checks the pulse widths of the module servo on a PWM interface in memory: none from the `mod` line to the first run
 * of the schedule, also in a stage that fails, then those of the value. A fault holds the output low.
 */

#include "core/config.h"
#include "core/fault.h"
#include "core/identity.h"
#include "core/interface_types.h"
#include "core/link.h"
#include "core/module.h"
#include "core/param.h"
#include "core/scheduler.h"
#include "core/test/test_disk.h"
#include "core/test/test_interface.h"
#include "integration/rtos.h"
#include "common/output/servo_md.h"

#include "greatest.h"
#include "integration/test/test_alloc.h"

#include <stdint.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SERVO_TEST_WAIT_TICKS 20
/* 20 ms in steps of 1 us */
#define SERVO_TEST_PERIOD_TICKS 20000

/* An output in memory */
typedef struct servo_test_pwm_s {
    /* First, so the interface is the output */
    if_pwm_t pwm;
    if_pwm_cf_t config;
    bool refuse;
    uint32_t width;
    int set_count;
    int hold_low_count;
    /* The inputs of the module: the next load resets the tables that find them by name */
    float *value;
    sc_t *sched;
    /* Of the module */
    void *storage;
} servo_test_pwm_t;

static int servo_test_configure(
    if_pwm_t *iface,
    const if_pwm_cf_t *config)
{
    servo_test_pwm_t *output = (servo_test_pwm_t *) iface;

    output->config = *config;
    output->width = 0;
    return output->refuse ? -1 : 0;
}

static uint32_t servo_test_get_period_ticks(
    const if_pwm_t *iface)
{
    return SERVO_TEST_PERIOD_TICKS;
}

static void servo_test_set_width(
    if_pwm_t *iface,
    uint32_t width)
{
    servo_test_pwm_t *output = (servo_test_pwm_t *) iface;

    output->width = width;
    output->set_count++;
}

static void servo_test_hold_low(
    if_pwm_t *iface)
{
    ((servo_test_pwm_t *) iface)->hold_low_count++;
}

#define SERVO_TEST_PWM                                           \
    {                                                            \
        .pwm =                                                   \
            {                                                    \
                .configure = servo_test_configure,               \
                .get_period_ticks = servo_test_get_period_ticks, \
                .set_width = servo_test_set_width,               \
                .hold_low = servo_test_hold_low,                 \
            },                                                   \
    }

/**
 * Loads a stage with the running schedule <stage>_s and the parameter <stage>_v, and initializes the module on them, as
 * a `mod` line of a later stage does
 *
 * @return the result of the init of the module, or -2 if the test cannot set up
 */
static int servo_test_create(
    servo_test_pwm_t *output,
    const char *stage,
    float value)
{
    char cfg[256];
    char schedule[16];
    char name[16];
    md_arg_t args[3];
    int i;

    snprintf(schedule, sizeof(schedule), "%s_s", stage);
    snprintf(name, sizeof(name), "@%s_v", stage);
    snprintf(
        cfg,
        sizeof(cfg),
        "begin %s 0.1\n"
        "sch %s 0\n"
        "mod - sch_manual %s 1000\n"
        "var %s float 0\n"
        "end %s\n",
        stage,
        schedule,
        schedule,
        &name[1],
        stage);
    if (test_disk_load(cfg, strlen(cfg)) < 0) {
        return -2;
    }

    output->value = (float *) param_get_value_ptr(param_get(&name[1]));
    *output->value = value;
    output->sched = sc_get(schedule);

    args[SERVO_ARG_PWM_OUT].iface = test_if_handle(&output->pwm.header, PP_PWM);
    args[SERVO_ARG_SCHEDULE].sched = output->sched;
    args[SERVO_ARG_VALUE].name = name;
    for (i = 0; i < md_get_decl_count(); i++) {
        if (strcmp(md_get_decl_by_id(i)->name, "servo") == 0) {
            output->storage = test_alloc(servo_storage_size);
            return servo_init(md_get_decl_by_id(i), "-", args, output->storage);
        }
    }
    return -2;
}

static uint32_t servo_test_run(
    const servo_test_pwm_t *output)
{
    sc_trigger(output->sched);
    rtos_delay(SERVO_TEST_WAIT_TICKS);
    return output->width;
}

/**
 * The first pulse has the first value, not the middle of 1500 ticks
 *
 * @verifies nffwcom-out-4@1
 */
TEST servo_test_start(
    void)
{
    static servo_test_pwm_t output = SERVO_TEST_PWM;
    char reason[IDENTITY_REASON_SIZE];

    ASSERT_EQ(0, servo_test_create(&output, "sa", -1.0f));
    ASSERT_EQ(PWM_MODE_CYCLIC, output.config.mode);
    ASSERT_EQ(50, output.config.u.cyclic.frequency_hz);
    ASSERT_EQ(0, output.width);
    /* The schedule runs already, without the module until the stage starts */
    ASSERT_EQ(0, servo_test_run(&output));

    ASSERT_EQ(0, lk_connect(reason));
    ASSERT_EQ(0, sc_start(reason));
    ASSERT_EQ(0, output.width);
    ASSERT_EQ(0, output.set_count);
    ASSERT_EQ(1000, servo_test_run(&output));
    /* Once per run: the driver repeats the pulse */
    ASSERT_EQ(1, output.set_count);

    *output.value = 0.0f;
    ASSERT_EQ(1500, servo_test_run(&output));
    *output.value = 0.5f;
    ASSERT_EQ(1750, servo_test_run(&output));
    /* 1499.95, 1499.25 and 1500.75 ticks */
    *output.value = -0.0001f;
    ASSERT_EQ(1500, servo_test_run(&output));
    *output.value = -0.0015f;
    ASSERT_EQ(1499, servo_test_run(&output));
    *output.value = 0.0015f;
    ASSERT_EQ(1501, servo_test_run(&output));
    *output.value = 3.0f;
    ASSERT_EQ(2000, servo_test_run(&output));
    *output.value = -3.0f;
    ASSERT_EQ(1000, servo_test_run(&output));
    *output.value = 1.0f;
    ASSERT_EQ(2000, servo_test_run(&output));
    *output.value = -INFINITY;
    ASSERT_EQ(1000, servo_test_run(&output));
    *output.value = INFINITY;
    ASSERT_EQ(2000, servo_test_run(&output));
    PASS();
}

/**
 * A NaN gives no pulse at first, and later keeps the last one
 *
 * @verifies nffwcom-out-3@1
 */
TEST servo_test_nan(
    void)
{
    static servo_test_pwm_t output = SERVO_TEST_PWM;
    char reason[IDENTITY_REASON_SIZE];

    ASSERT_EQ(0, servo_test_create(&output, "sn", NAN));
    ASSERT_EQ(0, lk_connect(reason));
    ASSERT_EQ(0, sc_start(reason));
    ASSERT_EQ(0, servo_test_run(&output));
    ASSERT_EQ(0, output.set_count);

    *output.value = 0.5f;
    ASSERT_EQ(1750, servo_test_run(&output));
    *output.value = NAN;
    ASSERT_EQ(1750, servo_test_run(&output));
    *output.value = -NAN;
    ASSERT_EQ(1750, servo_test_run(&output));
    ASSERT_EQ(1, output.set_count);

    *output.value = INFINITY;
    ASSERT_EQ(2000, servo_test_run(&output));
    *output.value = -INFINITY;
    ASSERT_EQ(1000, servo_test_run(&output));
    PASS();
}

/**
 * An output that does not reach the 50 Hz of the pulses
 *
 * @verifies nffwcom-dev-5@2
 */
TEST servo_test_refuses(
    void)
{
    static servo_test_pwm_t output = SERVO_TEST_PWM;

    output.refuse = true;
    ASSERT_EQ(-1, servo_test_create(&output, "sr", 0.5f));
    ASSERT_EQ(0, servo_test_run(&output));
    ASSERT_EQ(0, output.set_count);
    PASS();
}

/**
 * A stage that fails after the `mod` line: at the links, or at the schedules
 *
 * @verifies nffwcom-out-5@1
 */
TEST servo_test_failed_stage(
    void)
{
    static servo_test_pwm_t links = SERVO_TEST_PWM;
    static servo_test_pwm_t schedules = SERVO_TEST_PWM;
    char reason[IDENTITY_REASON_SIZE];
    const float *missing;

    ASSERT_EQ(0, servo_test_create(&links, "sb", 0.5f));
    ASSERT_EQ(0, lk_request("sb_none.out", LK_TYPE_FLOAT, (const void **) &missing));
    ASSERT_EQ(-1, lk_connect(reason));
    ASSERT_EQ(0, servo_test_run(&links));
    ASSERT_EQ(0, servo_test_run(&links));

    ASSERT_EQ(0, servo_test_create(&schedules, "sc", 0.5f));
    ASSERT_EQ(0, lk_connect(reason));
    /* Without a source. It stays, so no later start of this program succeeds */
    ASSERT(sc_define("sc_none", 0) != NULL);
    ASSERT_EQ(-1, sc_start(reason));
    ASSERT_EQ(0, servo_test_run(&schedules));
    ASSERT_EQ(0, servo_test_run(&schedules));

    /* A module of a failed stage has its output, so its handler runs too, also when another module has overwritten the
     * storage */
    memset(links.storage, 0xff, servo_storage_size);
    ASSERT_EQ(0, links.hold_low_count);
    fault_run_handlers();
    ASSERT_EQ(1, links.hold_low_count);
    ASSERT_EQ(1, schedules.hold_low_count);
    PASS();
}

SUITE(servo_suite)
{
    RUN_TEST(servo_test_start);
    RUN_TEST(servo_test_nan);
    RUN_TEST(servo_test_refuses);
    /* Last, as it leaves a schedule without a source */
    RUN_TEST(servo_test_failed_stage);
}

GREATEST_MAIN_DEFS();

static void servo_test_task(
    void *storage)
{
    if (!test_disk_start()) {
        fprintf(stderr, "[test error]: Cannot set up\n");
        exit(EXIT_FAILURE);
    }
    RUN_SUITE(servo_suite);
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
    RTOS_TASK_SYSTEM(MAIN, NULL, servo_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
