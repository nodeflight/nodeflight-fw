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
 * Checks sch_monitor through a configuration, in simulated model time: the test sets the time and triggers each run.
 * The test task is below the schedules, so a trigger returns after the run.
 */

#include "core/identity.h"
#include "core/link.h"
#include "core/scheduler.h"
#include "core/test/test_disk.h"
#include "integration/rtos.h"
#include "model_time_sim.h"

#include "greatest.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SCH_MONITOR_TEST_MAX_AGE_US 10000

/*
 * One monitor in each direction, as either schedule can have the higher priority. sch_decim gives the schedules a
 * source, whose triggers the test does not reach.
 */
static const char sch_monitor_test_cfg[] = "begin m 0.1\n"
                                           "sch low 1\n"
                                           "sch high 4\n"
                                           "mod - sch_decim low low 1000000 1\n"
                                           "mod - sch_decim high high 1000000 1\n"
                                           "mod from_low sch_monitor low high 0.01\n"
                                           "mod from_high sch_monitor high low 0.01\n"
                                           "end m\n";

static const bool *sch_monitor_test_from_low;
static const bool *sch_monitor_test_from_high;

static const bool *sch_monitor_test_link(
    const char *name)
{
    lk_type_t type;
    const void *value = lk_find(name, &type);

    return (value != NULL && type == LK_TYPE_BOOL) ? value : NULL;
}

static void sch_monitor_test_go_on(
    uint64_t us)
{
    model_time_set((model_time_t) {.us = model_time_now().us + us});
}

/**
 * Runs the monitoring schedule and returns the output
 */
static bool sch_monitor_test_check(
    const char *schedule,
    const bool *healthy)
{
    sc_trigger(sc_get(schedule));
    return *healthy;
}

/* From time 0 on, where a run at 0 and none could be mixed up */
TEST sch_monitor_test_first_run(
    void)
{
    ASSERT_EQ(0, model_time_now().us);
    ASSERT_FALSE(*sch_monitor_test_from_low);
    ASSERT_FALSE(sch_monitor_test_check("low", sch_monitor_test_from_low));
    sch_monitor_test_go_on(1);
    ASSERT_FALSE(sch_monitor_test_check("low", sch_monitor_test_from_low));

    sc_trigger(sc_get("high"));
    /* Written by the monitoring schedule only */
    ASSERT_FALSE(*sch_monitor_test_from_low);
    ASSERT(sch_monitor_test_check("low", sch_monitor_test_from_low));
    PASS();
}

static enum greatest_test_res sch_monitor_test_age(
    const char *monitoring,
    const char *monitored,
    const bool *healthy)
{
    int i;

    for (i = 0; i < 3; i++) {
        sc_trigger(sc_get(monitored));
        ASSERT(sch_monitor_test_check(monitoring, healthy));
        sch_monitor_test_go_on(SCH_MONITOR_TEST_MAX_AGE_US);
        ASSERT(sch_monitor_test_check(monitoring, healthy));
        sch_monitor_test_go_on(1);
        /* Keeps its value until the monitoring schedule runs */
        ASSERT(*healthy);
        ASSERT_FALSE(sch_monitor_test_check(monitoring, healthy));
    }
    PASS();
}

TEST sch_monitor_test_max_age(
    void)
{
    CHECK_CALL(sch_monitor_test_age("low", "high", sch_monitor_test_from_low));
    CHECK_CALL(sch_monitor_test_age("high", "low", sch_monitor_test_from_high));
    PASS();
}

/* An age in 32 bits of microseconds or milliseconds would be small again at some of these times */
TEST sch_monitor_test_stays_stopped(
    void)
{
    static const uint64_t wraps_us[] = {
        UINT64_C(1) << 31,
        UINT64_C(1) << 32,
        UINT64_C(1) << 33,
        UINT64_C(1000) << 32,
        UINT64_C(1) << 52,
    };
    uint64_t stopped_us;
    size_t i;
    int64_t offset;

    sc_trigger(sc_get("high"));
    stopped_us = model_time_now().us;
    ASSERT(sch_monitor_test_check("low", sch_monitor_test_from_low));
    for (i = 0; i < sizeof(wraps_us) / sizeof(wraps_us[0]); i++) {
        for (offset = -2 * SCH_MONITOR_TEST_MAX_AGE_US; offset <= 2 * SCH_MONITOR_TEST_MAX_AGE_US; offset += 1000) {
            model_time_set((model_time_t) {.us = stopped_us + wraps_us[i] + (uint64_t) offset});
            ASSERT_FALSE(sch_monitor_test_check("low", sch_monitor_test_from_low));
        }
    }
    /* Runs again */
    sc_trigger(sc_get("high"));
    ASSERT(sch_monitor_test_check("low", sch_monitor_test_from_low));
    PASS();
}

/* The names of the schedules are new in each load, as the schedules stay */
static enum greatest_test_res sch_monitor_test_refuses(
    const char *stage,
    const char *monitored,
    const char *max_age,
    const char *reason)
{
    char cfg[256];

    snprintf(
        cfg,
        sizeof(cfg),
        "begin %s 0.1\nsch %s_a 0\nsch %s_b 1\nmod m sch_monitor %s_a %s_%s %s\nend %s\n",
        stage,
        stage,
        stage,
        stage,
        stage,
        monitored,
        max_age,
        stage);
    ASSERT_EQ(-1, test_disk_load(cfg, strlen(cfg)));
    ASSERT_STR_EQ(reason, identity_get_load_reason());
    PASS();
}

TEST sch_monitor_test_bad_arguments(
    void)
{
    CHECK_CALL(sch_monitor_test_refuses("r0", "b", "0", "Bad max_age, 0<x<=60"));
    CHECK_CALL(sch_monitor_test_refuses("r1", "b", "-0.01", "Bad max_age, 0<x<=60"));
    CHECK_CALL(sch_monitor_test_refuses("r2", "b", "60.1", "Bad max_age, 0<x<=60"));
    CHECK_CALL(sch_monitor_test_refuses("r3", "a", "0.01", "Sch r3_a monitors itself"));
    PASS();
}

SUITE(sch_monitor_test)
{
    RUN_TEST(sch_monitor_test_first_run);
    RUN_TEST(sch_monitor_test_max_age);
    RUN_TEST(sch_monitor_test_stays_stopped);
    /* Last: each load replaces the links of the one before */
    RUN_TEST(sch_monitor_test_bad_arguments);
}

GREATEST_MAIN_DEFS();

static void sch_monitor_test_task(
    void *storage)
{
    model_time_simulate();
    if (!test_disk_start() || test_disk_load(sch_monitor_test_cfg, sizeof(sch_monitor_test_cfg) - 1) != 0) {
        fprintf(stderr, "[test error]: Cannot set up: %s\n", identity_get_load_reason());
        exit(EXIT_FAILURE);
    }
    sch_monitor_test_from_low = sch_monitor_test_link("from_low.healthy");
    sch_monitor_test_from_high = sch_monitor_test_link("from_high.healthy");
    if (sch_monitor_test_from_low == NULL || sch_monitor_test_from_high == NULL) {
        fprintf(stderr, "[test error]: Missing output\n");
        exit(EXIT_FAILURE);
    }
    RUN_SUITE(sch_monitor_test);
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
    RTOS_TASK_SYSTEM(MAIN, NULL, sch_monitor_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
