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
 * Checks a full log: log_println() drops the line and returns, log_synced_println() waits, and the log task reports the
 * number of dropped lines. An output holds the log task, as a USB port does that the host does not read.
 */

#include "core/log.h"
#include "integration/rtos.h"

#include "greatest.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Longer than the time to a report without a line */
#define LOG_TEST_TIMEOUT_MS 3000

#define LOG_TEST_TASK_STACK_WORDS 1024
/* Below and above the log task, which has 2 */
#define LOG_TEST_PRIORITY_LOW  1
#define LOG_TEST_PRIORITY_HIGH 3

#define LOG_TEST_DROPPERS      4
#define LOG_TEST_DROPPER_LINES 5000

typedef RTOS_TASK_MEMORY(LOG_TEST_TASK_STACK_WORDS) log_test_task_memory_t;

/* Of log.c, for the wrap */
extern rtos_atomic_u32_t logs_dropped;

static volatile bool log_test_hold;
static rtos_task_t *log_test_log_task;
static char log_test_lines[32][LOG_MAX_LEN + 1];
static volatile int log_test_count;

static rtos_atomic_u32_t log_test_done;

static void log_test_handler(
    rtos_task_t *task,
    rtos_tick_t tick,
    const char *message,
    void *storage)
{
    log_test_log_task = rtos_task_current();
    while (log_test_hold) {
        rtos_task_notify_wait(RTOS_NOTIFY_EVENT, UINT32_MAX, NULL, RTOS_WAIT_FOREVER);
    }
    if (log_test_count < (int) (sizeof(log_test_lines) / sizeof(log_test_lines[0]))) {
        strcpy(log_test_lines[log_test_count], message);
    }
    log_test_count++;
}

/* Fills the queue behind a line that the output holds */
static void log_test_fill(
    void)
{
    int i;

    log_test_count = 0;
    log_test_hold = true;
    for (i = 0; i < LOG_QUEUE_LEN + 1; i++) {
        log_println("%d", i);
    }
}

static void log_test_release(
    void)
{
    log_test_hold = false;
    rtos_task_notify(log_test_log_task, RTOS_NOTIFY_EVENT, 1);
}

static bool log_test_wait_count(
    int count)
{
    int i;

    for (i = 0; i < LOG_TEST_TIMEOUT_MS && log_test_count < count; i++) {
        rtos_delay(rtos_ms_to_ticks(1));
    }
    return log_test_count == count;
}

/* The report comes behind the lines of the queue, and without a further line */
TEST log_test_drop(
    void)
{
    log_test_fill();
    /* Would not return if they waited */
    log_println("a");
    log_println("b");
    log_println("c");
    ASSERT_EQ(0, log_test_count);

    log_test_release();
    ASSERT(log_test_wait_count(LOG_QUEUE_LEN + 2));
    ASSERT_STR_EQ("0", log_test_lines[0]);
    ASSERT_STR_EQ("8", log_test_lines[LOG_QUEUE_LEN]);
    ASSERT_STR_EQ("... dropped 3 messages", log_test_lines[LOG_QUEUE_LEN + 1]);

    /* Each drop is reported once */
    log_println("next");
    rtos_delay(rtos_ms_to_ticks(LOG_TEST_TIMEOUT_MS / 2));
    ASSERT_EQ(LOG_QUEUE_LEN + 3, log_test_count);
    ASSERT_STR_EQ("next", log_test_lines[LOG_QUEUE_LEN + 2]);
    PASS();
}

/* A count without a line, as of a task that was interrupted before it counted */
TEST log_test_late_count(
    void)
{
    log_test_count = 0;
    rtos_atomic_u32_add(&logs_dropped, 2);
    ASSERT(log_test_wait_count(1));
    ASSERT_STR_EQ("... dropped 2 messages", log_test_lines[0]);
    PASS();
}

TEST log_test_wrap(
    void)
{
    log_test_count = 0;
    rtos_atomic_u32_store(&logs_dropped, UINT32_MAX - 1);
    ASSERT(log_test_wait_count(1));

    log_test_fill();
    log_println("a");
    log_println("b");
    log_println("c");
    ASSERT_EQ(1, rtos_atomic_u32_load(&logs_dropped));
    log_test_release();
    ASSERT(log_test_wait_count(LOG_QUEUE_LEN + 2));
    ASSERT_STR_EQ("... dropped 3 messages", log_test_lines[LOG_QUEUE_LEN + 1]);
    PASS();
}

static void log_test_synced_task(
    void *storage)
{
    log_synced_println("synced");
    rtos_atomic_u32_add(&log_test_done, 1);
    rtos_task_suspend_self();
}

TEST log_test_synced(
    void)
{
    static log_test_task_memory_t memory;

    log_test_fill();
    rtos_atomic_u32_store(&log_test_done, 0);
    rtos_task_create_system(
        NULL,
        &memory.tcb,
        memory.stack,
        log_test_synced_task,
        NULL,
        "synced",
        LOG_TEST_TASK_STACK_WORDS,
        LOG_TEST_PRIORITY_HIGH);
    rtos_delay(rtos_ms_to_ticks(20));
    ASSERT_EQ(0, rtos_atomic_u32_load(&log_test_done));

    log_test_release();
    ASSERT(log_test_wait_count(LOG_QUEUE_LEN + 2));
    ASSERT_EQ(1, rtos_atomic_u32_load(&log_test_done));
    ASSERT_STR_EQ("synced", log_test_lines[LOG_QUEUE_LEN + 1]);
    PASS();
}

static void log_test_dropper_task(
    void *storage)
{
    int i;

    for (i = 0; i < LOG_TEST_DROPPER_LINES; i++) {
        log_println("drop");
        /* Lets a task of the other priority in, at different places */
        if (i % 512 == *(const int *) storage) {
            rtos_delay(1);
        }
    }
    rtos_atomic_u32_add(&log_test_done, 1);
    rtos_task_suspend_self();
}

/* Tasks above and below the log task interrupt each other in the count */
TEST log_test_drop_tasks(
    void)
{
    static log_test_task_memory_t memory[LOG_TEST_DROPPERS];
    static int offsets[LOG_TEST_DROPPERS];
    char expected[LOG_MAX_LEN + 1];
    int i;

    log_test_fill();
    rtos_atomic_u32_store(&log_test_done, 0);
    for (i = 0; i < LOG_TEST_DROPPERS; i++) {
        offsets[i] = i * 100;
        rtos_task_create_system(
            NULL,
            &memory[i].tcb,
            memory[i].stack,
            log_test_dropper_task,
            &offsets[i],
            "drop",
            LOG_TEST_TASK_STACK_WORDS,
            i % 2 == 0 ? LOG_TEST_PRIORITY_LOW : LOG_TEST_PRIORITY_HIGH);
    }
    for (i = 0; i < LOG_TEST_TIMEOUT_MS && rtos_atomic_u32_load(&log_test_done) < LOG_TEST_DROPPERS; i++) {
        rtos_delay(rtos_ms_to_ticks(1));
    }
    ASSERT_EQ(LOG_TEST_DROPPERS, rtos_atomic_u32_load(&log_test_done));

    log_test_release();
    ASSERT(log_test_wait_count(LOG_QUEUE_LEN + 2));
    snprintf(expected, sizeof(expected), "... dropped %d messages", LOG_TEST_DROPPERS * LOG_TEST_DROPPER_LINES);
    ASSERT_STR_EQ(expected, log_test_lines[LOG_QUEUE_LEN + 1]);
    PASS();
}

SUITE(log_suite)
{
    RUN_TEST(log_test_drop);
    RUN_TEST(log_test_late_count);
    RUN_TEST(log_test_wrap);
    RUN_TEST(log_test_synced);
    RUN_TEST(log_test_drop_tasks);
}

GREATEST_MAIN_DEFS();

static void log_test_task(
    void *storage)
{
    static log_output_t output;

    log_init();
    log_register(&output, log_test_handler, NULL);
    RUN_SUITE(log_suite);
    GREATEST_PRINT_REPORT();
    exit(greatest_all_passed() ? EXIT_SUCCESS : EXIT_FAILURE);
}

int main(
    int argc,
    char **argv)
{
    GREATEST_MAIN_BEGIN();

    rtos_init();
    RTOS_TASK_SYSTEM(MAIN, NULL, log_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
