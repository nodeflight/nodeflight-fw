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
 * test_interval - measures the time between the runs of a schedule, for the scripts tools/board/interval_*_tests.py
 *
 * It runs after the last module of the schedule, where a motor output stands: so an interval includes the jitter of the
 * start and that of the modules before.
 *
 *   mod <name> test_interval <schedule> <run> <count> <limit>
 */

#include "core/link.h"
#include "core/module.h"
#include "core/scheduler.h"
#include "integration/rtos_time.h"
#include "target/driver_test/test_interval_md.h"

#include <stdint.h>

typedef struct test_interval_s {
    const int32_t *run;
    const int32_t *count;
    const int32_t *limit;

    /* Outputs. A measurement is active while ready and done differ */
    int32_t ready;
    int32_t done;
    int32_t intervals;
    int32_t below;
    int32_t shortest_us;
    int32_t longest_us;

    /* Of the run before, in an active measurement */
    uint32_t last_us;
} test_interval_t;

static void test_interval_sched_init(
    float period_sec,
    void *storage)
{
}

static void test_interval_add(
    test_interval_t *test,
    int32_t interval_us)
{
    if (test->intervals == 0 || interval_us < test->shortest_us) {
        test->shortest_us = interval_us;
    }
    if (interval_us > test->longest_us) {
        test->longest_us = interval_us;
    }
    if (interval_us < *test->limit) {
        test->below++;
    }
    test->intervals++;
}

static void test_interval_sched_run(
    void *storage)
{
    test_interval_t *test = storage;
    uint32_t now_us = rtos_time_us();
    int32_t run = *test->run;

    if (run != test->ready) {
        test->ready = run;
        test->intervals = 0;
        test->below = 0;
        test->shortest_us = 0;
        test->longest_us = 0;
    } else if (test->ready != test->done) {
        test_interval_add(test, (int32_t) (now_us - test->last_us));
        if (test->intervals >= *test->count) {
            test->done = test->ready;
        }
    }
    test->last_us = now_us;
}

MD_STORAGE(test_interval, test_interval_t);

int test_interval_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    test_interval_t *test = storage;

    if (lk_register(
            md,
            name,
            &test->ready,
            &test->done,
            &test->intervals,
            &test->below,
            &test->shortest_us,
            &test->longest_us) < 0 ||
        lk_request(args[TEST_INTERVAL_ARG_RUN].name, LK_TYPE_INT, (const void **) &test->run) < 0 ||
        lk_request(args[TEST_INTERVAL_ARG_COUNT].name, LK_TYPE_INT, (const void **) &test->count) < 0 ||
        lk_request(args[TEST_INTERVAL_ARG_LIMIT].name, LK_TYPE_INT, (const void **) &test->limit) < 0) {
        return -1;
    }
    /* After the last client, and for a schedule of an earlier stage */
    return sc_register_observer(
        args[TEST_INTERVAL_ARG_SCHEDULE].sched, test_interval_sched_init, test_interval_sched_run, test);
}
