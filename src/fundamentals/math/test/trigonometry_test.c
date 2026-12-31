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
 * Checks sin_f through a configuration: the input is a parameter written between the runs of a schedule, the output
 * is read from the link. The tests run in a task of the RTOS, as the schedule runs in tasks.
 */

#include "core/scheduler.h"
#include "core/module.h"
#include "core/identity.h"
#include "core/link.h"
#include "core/param.h"
#include "core/test/test_disk.h"

#include "integration/rtos.h"

#include "greatest.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TRIGONOMETRY_TEST_WAIT_TICKS 20
#define TRIGONOMETRY_TEST_TOL        1e-6f

static const float *trigonometry_test_out;
static sc_t *trigonometry_test_sched;
static uint32_t trigonometry_test_runs;

/**
 * Loads a stage with the schedule `<stage>_s`, the parameter `v` as input and the line `mod s sin_f <stage>_s @v`;
 * returns the result of the load
 *
 * The schedule is its own source with a decimation factor the test never reaches: only the test triggers it.
 */
static int trigonometry_test_load(
    const char *stage)
{
    char cfg[256];
    char name[32];
    const float *out = NULL;
    char reason[IDENTITY_REASON_SIZE];

    snprintf(
        cfg,
        sizeof(cfg),
        "begin %s 0.1\n"
        "sch %s_s 0\n"
        "mod - sch_manual %s_s 1000\n"
        "var v float 0\n"
        "mod s sin_f %s_s @v\n"
        "end %s\n",
        stage,
        stage,
        stage,
        stage,
        stage);
    if (test_disk_load(cfg, strlen(cfg)) < 0) {
        return -1;
    }
    if (lk_request("s.out", LK_TYPE_FLOAT, (const void **) &out) < 0 || lk_connect(reason) < 0) {
        return -1;
    }
    snprintf(name, sizeof(name), "%s_s", stage);
    trigonometry_test_sched = sc_get(name);
    trigonometry_test_out = out;
    trigonometry_test_runs = 0;
    return trigonometry_test_sched != NULL ? 0 : -1;
}

/**
 * Sets the input, through the pointer so that a NaN and an infinity pass, runs the schedule once and waits for the
 * run; returns the output, or 42 if the run did not happen
 */
static float trigonometry_test_run(
    float in)
{
    sc_timing_t timing;

    *(float *) param_get_value_ptr(param_get("v")) = in;
    sc_trigger(trigonometry_test_sched);
    rtos_delay(TRIGONOMETRY_TEST_WAIT_TICKS);
    sc_get_timing(trigonometry_test_sched, &timing);
    trigonometry_test_runs++;
    if (timing.runs != trigonometry_test_runs) {
        return 42.0f;
    }
    return *trigonometry_test_out;
}

TEST trigonometry_test_sin(
    void)
{
    ASSERT_EQ(0, trigonometry_test_load("ts"));
    ASSERT_EQ(0.0f, *trigonometry_test_out);
    ASSERT_IN_RANGE(0.0f, trigonometry_test_run(0.0f), TRIGONOMETRY_TEST_TOL);
    ASSERT_IN_RANGE(1.0f, trigonometry_test_run(1.57079633f), TRIGONOMETRY_TEST_TOL);
    ASSERT_IN_RANGE(-1.0f, trigonometry_test_run(-1.57079633f), TRIGONOMETRY_TEST_TOL);
    ASSERT_IN_RANGE(0.0f, trigonometry_test_run(3.14159265f), TRIGONOMETRY_TEST_TOL);
    ASSERT_IN_RANGE(0.5f, trigonometry_test_run(0.52359878f), TRIGONOMETRY_TEST_TOL);
    PASS();
}

/* @verifies nffwfun-calc-5@1 */
TEST trigonometry_test_nan(
    void)
{
    ASSERT_EQ(0, trigonometry_test_load("tn"));
    ASSERT(isnan(trigonometry_test_run(NAN)));
    ASSERT(isnan(trigonometry_test_run(INFINITY)));
    ASSERT_IN_RANGE(1.0f, trigonometry_test_run(1.57079633f), TRIGONOMETRY_TEST_TOL);
    PASS();
}

SUITE(trigonometry_sin)
{
    RUN_TEST(trigonometry_test_sin);
    RUN_TEST(trigonometry_test_nan);
}

GREATEST_MAIN_DEFS();

static void trigonometry_test_task(
    void *storage)
{
    if (!test_disk_start()) {
        fprintf(stderr, "[test error]: Cannot set up\n");
        exit(EXIT_FAILURE);
    }
    RUN_SUITE(trigonometry_sin);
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
    RTOS_TASK_SYSTEM(MAIN, NULL, trigonometry_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
