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
 * Checks the table of the tasks, and that no tick passes without a run of the other tasks while the table searches the
 * free stack of all tasks. The tests run in a task of the RTOS, at the lowest priority but idle, as on a device.
 */

#include "core/task_trace.h"
#include "core/interface.h"
#include "core/log.h"
#include "core/scheduler.h"
#include "integration/rtos.h"

#include "greatest.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The most that a stack can have, 512 KB each on a 64-bit host: the search of all takes several ticks */
#define TASK_TRACE_TEST_STACK_WORDS UINT16_MAX
#define TASK_TRACE_TEST_STACKS      28
/* The tables are printed until this many ticks have passed: the time of one depends on the speed of the host */
#define TASK_TRACE_TEST_TICKS      100
#define TASK_TRACE_TEST_PRINTS_MAX 200
/* A table of more ticks shows a pause */
#define TASK_TRACE_TEST_PAUSE_TICKS 3

#define TASK_TRACE_TEST_WATCH_WORDS 1024

/* Above the test task and the log task */
#define TASK_TRACE_TEST_PRIORITY       2
#define TASK_TRACE_TEST_WATCH_PRIORITY 8

/* The lines from the last "num_tasks" on */
static char task_trace_test_lines[64][LOG_MAX_LEN + 1];
static volatile int task_trace_test_line_count;

static volatile uint32_t task_trace_test_runs;

static void task_trace_test_log_handler(
    rtos_task_t *task,
    rtos_tick_t tick,
    const char *message,
    void *storage)
{
    if (strncmp(message, "num_tasks", 9) == 0) {
        task_trace_test_line_count = 0;
    }
    if (task_trace_test_line_count < 64) {
        snprintf(task_trace_test_lines[task_trace_test_line_count], LOG_MAX_LEN + 1, "%s", message);
        task_trace_test_line_count++;
    }
}

static void task_trace_test_idle_task(
    void *storage)
{
    rtos_task_suspend_self();
}

/* Runs at each tick */
static void task_trace_test_watch_task(
    void *storage)
{
    for (;;) {
        rtos_delay(1);
        task_trace_test_runs++;
    }
}

/* The line of the task, NULL without one */
static const char *task_trace_test_find(
    const char *name)
{
    int i;

    for (i = 0; i < task_trace_test_line_count; i++) {
        const char *line = task_trace_test_lines[i];
        if (strlen(line) > 3 && strncmp(&line[3], name, strlen(name)) == 0 && line[3 + strlen(name)] == ' ') {
            return line;
        }
    }
    return NULL;
}

/* The tasks of the kernel and of the start are in the table too, with their states */
TEST task_trace_test_table(
    void)
{
    const char *line;

    task_trace_print();
    /* Lets the log task finish */
    rtos_delay(rtos_ms_to_ticks(20));

    ASSERT_STR_EQ("num_tasks = 4", task_trace_test_lines[0]);
    ASSERT_STR_EQ("ID ................name ....state time ...prio free", task_trace_test_lines[1]);
    line = task_trace_test_find("sys idle");
    ASSERT(line != NULL);
    ASSERT(strstr(line, " ready ") != NULL);
    ASSERT(strstr(line, " 0 ( 0) ") != NULL);
    line = task_trace_test_find("main");
    ASSERT(line != NULL);
    ASSERT(strstr(line, " running ") != NULL);
    /* Its time includes the start of the clock of the computer */
    ASSERT(strstr(line, " 100% ") != NULL);
    ASSERT(task_trace_test_find("sys log") != NULL);
    line = task_trace_test_find("watch");
    ASSERT(line != NULL);
    ASSERT(strstr(line, " blocked ") != NULL);
    ASSERT(strstr(line, " 8 ( 8) ") != NULL);
    PASS();
}

/*
 * Compares runs with ticks and not with time, as the port loses the ticks during a stall of the host. The kernel counts
 * those of a suspended scheduler and makes them up when it resumes, with one run for all of them. With a pause, each
 * table has about two runs, however long it takes, so the pause shows only if a table takes more than three ticks. A
 * loaded host can leave the ready task without a processor for many ticks, so one table with a run at four of five
 * ticks is enough: with a pause there is none.
 */
TEST task_trace_test_no_pause(
    void)
{
    static RTOS_TASK_MEMORY(TASK_TRACE_TEST_STACK_WORDS) memory[TASK_TRACE_TEST_STACKS];
    const char *line;
    rtos_tick_t start;
    uint32_t prints = 0;
    uint32_t long_prints = 0;
    bool no_pause = false;
    int i;

    for (i = 0; i < TASK_TRACE_TEST_STACKS; i++) {
        rtos_task_create_system(
            NULL,
            &memory[i].tcb,
            memory[i].stack,
            task_trace_test_idle_task,
            NULL,
            "stack",
            TASK_TRACE_TEST_STACK_WORDS,
            TASK_TRACE_TEST_PRIORITY);
    }

    /* Without the creation of the tasks, which fills their stacks */
    rtos_delay(2);
    start = rtos_tick_count();
    do {
        rtos_tick_t ticks = rtos_tick_count();
        uint32_t runs = task_trace_test_runs;

        task_trace_print();
        ticks = rtos_tick_count() - ticks;
        runs = task_trace_test_runs - runs;
        prints++;
        if (ticks > TASK_TRACE_TEST_PAUSE_TICKS) {
            long_prints++;
            no_pause = no_pause || runs * 5 >= ticks * 4;
        }
    } while (rtos_tick_count() - start < TASK_TRACE_TEST_TICKS && prints < TASK_TRACE_TEST_PRINTS_MAX);
    if (long_prints == 0) {
        SKIPm("host too fast to show a pause");
    }
    ASSERT(no_pause);

    rtos_delay(rtos_ms_to_ticks(20));
    ASSERT_STR_EQ("num_tasks = 32", task_trace_test_lines[0]);
    line = task_trace_test_find("stack");
    ASSERT(line != NULL);
    ASSERT(strstr(line, " suspended ") != NULL);
    PASS();
}

/* In this order: the second adds tasks */
SUITE(task_trace_test_suite)
{
    RUN_TEST(task_trace_test_table);
    RUN_TEST(task_trace_test_no_pause);
}

GREATEST_MAIN_DEFS();

static void task_trace_test_task(
    void *storage)
{
    static log_output_t output;
    static RTOS_TASK_MEMORY(TASK_TRACE_TEST_WATCH_WORDS) watch;

    log_init();
    task_trace_init();
    log_register(&output, task_trace_test_log_handler, NULL);
    rtos_task_create_system(
        NULL,
        &watch.tcb,
        watch.stack,
        task_trace_test_watch_task,
        NULL,
        "watch",
        TASK_TRACE_TEST_WATCH_WORDS,
        TASK_TRACE_TEST_WATCH_PRIORITY);

    RUN_SUITE(task_trace_test_suite);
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
    RTOS_TASK_SYSTEM(MAIN, NULL, task_trace_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
