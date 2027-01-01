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
 * test_schedule - triggers a schedule on each run of another one while a parameter is true, to stop it on command
 *
 *   mod - test_schedule <schedule_in> <schedule_out> <running>
 */

#include "core/config.h"
#include "core/link.h"
#include "core/module.h"
#include "core/scheduler.h"
#include "target/driver_test/test_schedule_md.h"

#include <stdbool.h>
#include <stddef.h>

typedef struct test_schedule_s {
    const bool *running;
    sc_t *out;
} test_schedule_t;

static void test_schedule_sched_init(
    float period_sec,
    void *storage)
{
}

static void test_schedule_sched_run(
    void *storage)
{
    const test_schedule_t *test = storage;

    if (*test->running) {
        sc_trigger(test->out);
    }
}

MD_STORAGE(test_schedule, test_schedule_t);

int test_schedule_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    test_schedule_t *test = storage;
    sc_t *in = args[TEST_SCHEDULE_ARG_SCHEDULE_IN].sched;
    const float period_sec = sc_get_period(in);

    /* The source of schedule_in comes before, as the period of schedule_out is not read again */
    if (period_sec <= 0.0f) {
        cf_error("Sch %s has no source", sc_get_name(in));
        return -1;
    }
    test->out = args[TEST_SCHEDULE_ARG_SCHEDULE_OUT].sched;
    if (lk_request(args[TEST_SCHEDULE_ARG_RUNNING].name, LK_TYPE_BOOL, (const void **) &test->running) < 0 ||
        sc_configure_source(test->out, period_sec) < 0) {
        return -1;
    }
    return sc_register_observer(in, test_schedule_sched_init, test_schedule_sched_run, test);
}
