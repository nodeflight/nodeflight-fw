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
 * test_log - writes numbered lines to the log, for the script tools/board/usb_functions_tests.py
 *
 *   mod <name> test_log <run> <count> <pause>
 */

#include "core/link.h"
#include "core/log.h"
#include "core/module.h"
#include "integration/rtos.h"
#include "target/driver_test/test_log_md.h"

#include <stdint.h>

/* Not in integration/sys_allocation.h, which has the tasks of the firmware. The priority of the log and of NFCP: below
 * them, a host that reads files without a pause leaves it no time. Above them, a long request of NFCP would hold up the
 * log but not the lines */
#define SYS_ALLOCATION_MD_TEST_LOG "test_log", 256, 2

#define TEST_LOG_POLL_MS 10

typedef struct test_log_s {
    const int32_t *run;
    const int32_t *count;
    const int32_t *pause;
    rtos_task_t *task;
    RTOS_TASK_STACK_MODULE(TEST_LOG) task_stack;
} test_log_t;

MD_STORAGE(test_log, test_log_t);

static void test_log_task(
    void *storage)
{
    const test_log_t *test = storage;
    int32_t last = *test->run;
    int32_t i;

    for (;;) {
        if (*test->run != last) {
            last = *test->run;
            for (i = 0; i < *test->count; i++) {
                log_println("[test]: run %ld line %ld", (long) last, (long) i);
                rtos_delay(rtos_ms_to_ticks(*test->pause));
            }
        }
        rtos_delay(rtos_ms_to_ticks(TEST_LOG_POLL_MS));
    }
}

int test_log_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    test_log_t *test = storage;

    if (lk_request(args[TEST_LOG_ARG_RUN].name, LK_TYPE_INT, (const void **) &test->run) < 0 ||
        lk_request(args[TEST_LOG_ARG_COUNT].name, LK_TYPE_INT, (const void **) &test->count) < 0 ||
        lk_request(args[TEST_LOG_ARG_PAUSE].name, LK_TYPE_INT, (const void **) &test->pause) < 0) {
        return -1;
    }
    return RTOS_TASK_MODULE(TEST_LOG, name, &test->task, &test->task_stack, test_log_task, test);
}
