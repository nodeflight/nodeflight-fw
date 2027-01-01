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
 * test_fault - reports the fault "test.fault" of its name each time a parameter changes
 *
 *   mod <name> test_fault <schedule> <number>
 */

#include "core/fault_monitor.h"
#include "core/link.h"
#include "core/module.h"
#include "core/scheduler.h"
#include "target/driver_test/test_fault_md.h"

#include <stddef.h>
#include <stdint.h>

typedef struct test_fault_s {
    fault_monitor_t *fault;
    const int32_t *number;
    int32_t last;
} test_fault_t;

static void test_fault_sched_init(
    float period_sec,
    void *storage)
{
    test_fault_t *test = storage;

    test->last = *test->number;
}

static void test_fault_sched_run(
    void *storage)
{
    test_fault_t *test = storage;
    const int32_t number = *test->number;

    if (number != test->last) {
        test->last = number;
        fault_monitor_report(test->fault);
    }
}

MD_STORAGE(test_fault, test_fault_t);

int test_fault_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    test_fault_t *test = storage;

    test->fault = fault_monitor_register("test.fault", name);
    if (test->fault == NULL ||
        lk_request(args[TEST_FAULT_ARG_NUMBER].name, LK_TYPE_INT, (const void **) &test->number) < 0) {
        return -1;
    }
    return sc_register_client(args[TEST_FAULT_ARG_SCHEDULE].sched, test_fault_sched_init, test_fault_sched_run, test);
}
