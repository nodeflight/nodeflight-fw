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
 * test_clock - measures the runs of a schedule by the model time, for the script tools/board/clock_tests.py
 *
 *   mod <name> test_clock <schedule> <active>
 */

#include "core/link.h"
#include "core/model_time.h"
#include "core/module.h"
#include "core/scheduler.h"
#include "target/driver_test/test_clock_md.h"

#include <stdint.h>

typedef struct test_clock_s {
    const int32_t *active;
    /* The run of the outputs */
    int32_t run;
    model_time_t first;
    model_time_t last;

    /* Outputs */
    float period;
    int32_t runs;
    int32_t time_us;
    int32_t shortest_us;
    int32_t longest_us;
} test_clock_t;

MD_STORAGE(test_clock, test_clock_t);

static void test_clock_start(
    float period_sec,
    void *storage)
{
    ((test_clock_t *) storage)->period = period_sec;
}

static void test_clock_run(
    void *storage)
{
    test_clock_t *test = storage;
    model_time_t now = model_time_now();
    int32_t active = *test->active;
    int32_t distance;

    if (active == 0) {
        return;
    }
    if (active != test->run) {
        test->run = active;
        test->first = now;
        test->runs = 1;
        test->time_us = 0;
        test->shortest_us = INT32_MAX;
        test->longest_us = INT32_MIN;
    } else {
        /* Negative for a time that goes back */
        distance = (int32_t) model_time_elapsed_us(now, test->last);
        test->shortest_us = distance < test->shortest_us ? distance : test->shortest_us;
        test->longest_us = distance > test->longest_us ? distance : test->longest_us;
        test->runs++;
        test->time_us = (int32_t) model_time_elapsed_us(now, test->first);
    }
    test->last = now;
}

int test_clock_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    test_clock_t *test = storage;

    if (lk_register(md, name, &test->period, &test->runs, &test->time_us, &test->shortest_us, &test->longest_us) < 0 ||
        lk_request(args[TEST_CLOCK_ARG_ACTIVE].name, LK_TYPE_INT, (const void **) &test->active) < 0) {
        return -1;
    }
    return sc_register_client(args[TEST_CLOCK_ARG_SCHEDULE].sched, test_clock_start, test_clock_run, test);
}
