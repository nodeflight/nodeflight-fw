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
 * Checks time_diff_f: the first run through a configuration and the real system time, the wrap of the microsecond
 * counter through timebase_elapsed_sec(), as the native system time cannot be set. The tests run in a task of the
 * RTOS, as the schedule runs in tasks.
 */

#include "core/scheduler.h"
#include "core/module.h"
#include "core/identity.h"
#include "core/link.h"
#include "core/test/test_disk.h"
#include "module/signal/timebase.h"

#include "integration/rtos.h"

#include "greatest.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TIMEBASE_TEST_WAIT_TICKS 20

/* A decimation factor the test never reaches: the schedule is its own source, triggered by the test only */
static const char timebase_test_cfg[] = "begin tb 0.1\n"
                                        "sch tb_s 0\n"
                                        "mod - sch_decim tb_s tb_s 2000000000 1000\n"
                                        "mod t time_diff_f tb_s\n"
                                        "end tb\n";

/**
 * Runs the schedule once and waits for the run
 */
static bool timebase_test_run(
    sc_t *sched,
    uint32_t runs)
{
    sc_timing_t timing;

    sc_trigger(sched);
    rtos_delay(TIMEBASE_TEST_WAIT_TICKS);
    sc_get_timing(sched, &timing);
    return timing.runs == runs;
}

/* The nominal period of 1 ms until the second run, then the measured time of about TIMEBASE_TEST_WAIT_TICKS ms */
TEST timebase_test_runs(
    void)
{
    float *out = NULL;
    char reason[IDENTITY_REASON_SIZE];
    sc_t *sched;

    ASSERT_EQ(0, test_disk_load(timebase_test_cfg, sizeof(timebase_test_cfg) - 1));
    ASSERT_EQ(0, lk_request("t.out", LK_TYPE_FLOAT, (void **) &out));
    ASSERT_EQ(0, lk_connect(reason));
    sched = sc_get("tb_s");
    ASSERT(sched != NULL);
    ASSERT_EQ(0.001f, *out);
    ASSERT(timebase_test_run(sched, 1));
    ASSERT_EQ(0.001f, *out);
    ASSERT(timebase_test_run(sched, 2));
    /* Wide bounds: the host may delay the test task */
    ASSERT(*out >= 0.015f);
    ASSERT(*out < 0.5f);
    PASS();
}

TEST timebase_test_elapsed(
    void)
{
    ASSERT_EQ(0.0f, timebase_elapsed_sec(0x10, 0x10));
    ASSERT_IN_RANGE(1.0f, timebase_elapsed_sec(1000000, 0), 1e-6f);
    ASSERT_IN_RANGE(0.25f, timebase_elapsed_sec(1250000, 1000000), 1e-6f);
    /* Across the wrap of the counter */
    ASSERT_IN_RANGE(10.0e-6f, timebase_elapsed_sec(5, 0xfffffffbu), 1e-12f);
    ASSERT_IN_RANGE(0.5f, timebase_elapsed_sec(400000, 0xfffffffbu - 99995), 1e-6f);
    /* A reading before the previous one is a wrap too: almost 2^32 us */
    ASSERT_IN_RANGE(4294.967f, timebase_elapsed_sec(0, 1), 1e-3f);
    PASS();
}

SUITE(timebase_suite)
{
    RUN_TEST(timebase_test_runs);
    RUN_TEST(timebase_test_elapsed);
}

GREATEST_MAIN_DEFS();

static void timebase_test_task(
    void *storage)
{
    if (!test_disk_start()) {
        fprintf(stderr, "[test error]: Cannot set up\n");
        exit(EXIT_FAILURE);
    }
    RUN_SUITE(timebase_suite);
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
    RTOS_TASK_SYSTEM(MAIN, NULL, timebase_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
