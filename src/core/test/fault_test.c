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
 * Checks the calls of the fault handlers of the modules: in the order of registration, each once, also with a fault in
 * one of them. The platform calls fault_run_handlers() again after a fault, and the handler that faulted never goes on.
 * Here a handler calls it itself, and the test looks at what has run until then.
 */

#include "core/fault.h"
#include "core/scheduler.h"
#include "core/test/test_disk.h"
#include "integration/rtos.h"

#include "greatest.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The numbers of the handlers in the order of their calls, and those that returned */
static char fault_test_called[FAULT_HANDLERS_MAX + 1];
static char fault_test_called_in_fault[FAULT_HANDLERS_MAX + 1];

static void fault_test_handler(
    void *storage)
{
    strncat(fault_test_called, storage, 1);
}

static void fault_test_faulting_handler(
    void *storage)
{
    fault_test_handler(storage);
    fault_run_handlers();
    strcpy(fault_test_called_in_fault, fault_test_called);
}

TEST fault_test_run(
    void)
{
    static char names[FAULT_HANDLERS_MAX][2];
    int i;

    /* Without a handler, a fault only halts */
    fault_run_handlers();

    for (i = 0; i < FAULT_HANDLERS_MAX; i++) {
        names[i][0] = 'a' + i;
        ASSERT_EQ(0, fault_register_handler(i == 1 ? fault_test_faulting_handler : fault_test_handler, names[i]));
    }
    /* Full: an error, and the handlers before stay */
    ASSERT_EQ(-1, fault_register_handler(fault_test_handler, "x"));
    ASSERT_STR_EQ("", fault_test_called);

    fault_run_handlers();
    ASSERT_STR_EQ("abcdefghijklmnop", fault_test_called_in_fault);
    ASSERT_STR_EQ("abcdefghijklmnop", fault_test_called);

    /* As after a fault behind the last handler */
    fault_run_handlers();
    ASSERT_STR_EQ("abcdefghijklmnop", fault_test_called);
    PASS();
}

SUITE(fault_suite)
{
    RUN_TEST(fault_test_run);
}

GREATEST_MAIN_DEFS();

/* The error of a full table names the line of the configuration, so there is one */
static void fault_test_task(
    void *storage)
{
    const char config[] = "begin a 0.1\nend a\n";

    if (!test_disk_start() || test_disk_load(config, strlen(config)) < 0) {
        fprintf(stderr, "[test error]: Cannot set up\n");
        exit(EXIT_FAILURE);
    }
    RUN_SUITE(fault_suite);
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
    RTOS_TASK_SYSTEM(MAIN, NULL, fault_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
