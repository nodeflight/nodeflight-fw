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
 * Checks map_f through a configuration: the input is a parameter written between the runs of a schedule, the output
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

#define ARITHMETIC_TEST_WAIT_TICKS 20

static const float *arithmetic_test_out;
static uint32_t arithmetic_test_runs;

/**
 * Loads a stage with the schedule `ms`, the parameter `v` as input and the line `mod m map_f ms @v <args>`; returns
 * the result of the load
 */
static int arithmetic_test_load(
    const char *stage,
    const char *args)
{
    char cfg[256];
    float *out = NULL;
    char reason[IDENTITY_REASON_SIZE];

    snprintf(
        cfg,
        sizeof(cfg),
        "begin %s 0.1\n"
        "sch %s_s 0\n"
        "mod - sch_decim %s_s %s_s 1000 1\n"
        "var v float 0\n"
        "mod m map_f %s_s @v %s\n"
        "end %s\n",
        stage,
        stage,
        stage,
        stage,
        stage,
        args,
        stage);
    if (test_disk_load(cfg, strlen(cfg)) < 0) {
        return -1;
    }
    if (lk_request("m.out", LK_TYPE_FLOAT, (void **) &out) < 0 || lk_connect(reason) < 0) {
        return -1;
    }
    arithmetic_test_out = out;
    arithmetic_test_runs = 0;
    return 0;
}

/**
 * Writes the input parameter, runs the schedule once and waits for the run
 */
static bool arithmetic_test_run(
    const char *stage,
    float in)
{
    char name[32];
    sc_t *sched;
    sc_timing_t timing;
    param_value_t value = {.f = in};

    snprintf(name, sizeof(name), "%s_s", stage);
    sched = sc_get(name);
    if (sched == NULL || param_set_value(param_get("v"), LK_TYPE_FLOAT, value) < 0) {
        return false;
    }
    sc_trigger(sched);
    rtos_delay(ARITHMETIC_TEST_WAIT_TICKS);
    sc_get_timing(sched, &timing);
    arithmetic_test_runs++;
    return timing.runs == arithmetic_test_runs;
}

TEST arithmetic_test_map_ascending(
    void)
{
    ASSERT_EQ(0, arithmetic_test_load("ma", "-9.5 9.5 -1 1"));
    ASSERT_EQ(0.0f, *arithmetic_test_out);
    ASSERT(arithmetic_test_run("ma", 0.0f));
    ASSERT_EQ(0.0f, *arithmetic_test_out);
    ASSERT(arithmetic_test_run("ma", 4.75f));
    ASSERT_IN_RANGE(0.5f, *arithmetic_test_out, 1e-6f);
    ASSERT(arithmetic_test_run("ma", 9.5f));
    ASSERT_IN_RANGE(1.0f, *arithmetic_test_out, 1e-6f);
    ASSERT(arithmetic_test_run("ma", 100.0f));
    ASSERT_EQ(1.0f, *arithmetic_test_out);
    ASSERT(arithmetic_test_run("ma", -100.0f));
    ASSERT_EQ(-1.0f, *arithmetic_test_out);
    ASSERT(arithmetic_test_run("ma", INFINITY));
    ASSERT_EQ(1.0f, *arithmetic_test_out);
    ASSERT(arithmetic_test_run("ma", -INFINITY));
    ASSERT_EQ(-1.0f, *arithmetic_test_out);
    PASS();
}

/* Offset input, inverted output */
TEST arithmetic_test_map_inverted(
    void)
{
    ASSERT_EQ(0, arithmetic_test_load("mi", "20 40 1 -1"));
    ASSERT(arithmetic_test_run("mi", 20.0f));
    ASSERT_IN_RANGE(1.0f, *arithmetic_test_out, 1e-6f);
    ASSERT(arithmetic_test_run("mi", 30.0f));
    ASSERT_IN_RANGE(0.0f, *arithmetic_test_out, 1e-6f);
    ASSERT(arithmetic_test_run("mi", 40.0f));
    ASSERT_IN_RANGE(-1.0f, *arithmetic_test_out, 1e-6f);
    ASSERT(arithmetic_test_run("mi", 0.0f));
    ASSERT_EQ(1.0f, *arithmetic_test_out);
    ASSERT(arithmetic_test_run("mi", 100.0f));
    ASSERT_EQ(-1.0f, *arithmetic_test_out);
    PASS();
}

/* in_min greater than in_max inverts the mapping as well */
TEST arithmetic_test_map_in_descending(
    void)
{
    ASSERT_EQ(0, arithmetic_test_load("md", "10 0 0 100"));
    ASSERT(arithmetic_test_run("md", 10.0f));
    ASSERT_EQ(0.0f, *arithmetic_test_out);
    ASSERT(arithmetic_test_run("md", 2.5f));
    ASSERT_IN_RANGE(75.0f, *arithmetic_test_out, 1e-4f);
    PASS();
}

/* A NaN gives the lower bound of the output interval, the smaller of out_min and out_max */
TEST arithmetic_test_map_nan(
    void)
{
    ASSERT_EQ(0, arithmetic_test_load("mn", "0 1 5 2"));
    ASSERT(arithmetic_test_run("mn", 0.5f));
    ASSERT_IN_RANGE(3.5f, *arithmetic_test_out, 1e-6f);
    /* Parameters refuse a NaN, so the input is set through the pointer */
    *(float *) param_get_value_ptr(param_get("v")) = NAN;
    sc_trigger(sc_get("mn_s"));
    rtos_delay(ARITHMETIC_TEST_WAIT_TICKS);
    ASSERT_EQ(2.0f, *arithmetic_test_out);
    PASS();
}

TEST arithmetic_test_map_empty_range(
    void)
{
    ASSERT_EQ(-1, arithmetic_test_load("me", "3 3 0 1"));
    ASSERT_EQ(IDENTITY_LOAD_STOP_CONFIG, identity_get_load_state());
    ASSERT_STR_EQ("Empty input range", identity_get_load_reason());
    PASS();
}

SUITE(arithmetic_map)
{
    RUN_TEST(arithmetic_test_map_ascending);
    RUN_TEST(arithmetic_test_map_inverted);
    RUN_TEST(arithmetic_test_map_in_descending);
    RUN_TEST(arithmetic_test_map_nan);
    RUN_TEST(arithmetic_test_map_empty_range);
}

GREATEST_MAIN_DEFS();

static void arithmetic_test_task(
    void *storage)
{
    if (!test_disk_start()) {
        fprintf(stderr, "[test error]: Cannot set up\n");
        exit(EXIT_FAILURE);
    }
    RUN_SUITE(arithmetic_map);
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
    RTOS_TASK_SYSTEM(MAIN, NULL, arithmetic_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
