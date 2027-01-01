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
 * test_time - reads the model time over and over, also with all interrupts off, for the script tools/board/clock_tests.py
 *
 * Only for the boards of the driver tests. With the interrupts off, no driver of an output runs: never on a board with
 * an ESC or another actuator.
 *
 *   mod <name> test_time <schedule> <run> <duration> <off>
 */

#include "core/link.h"
#include "core/model_time.h"
#include "core/module.h"
#include "core/scheduler.h"
#include "integration/rtos.h"
#include "target/driver_test/test_time_md.h"

#include <stdbool.h>
#include <stdint.h>

/* Not in integration/sys_allocation.h, which has the tasks of the firmware. Below the host access: it reads for a part of
 * the time without a pause */
#define SYS_ALLOCATION_MD_TEST_TIME "test_time", 256, 1

#define TEST_TIME_POLL_MS 10

/* Of each poll, with the interrupts on */
#define TEST_TIME_READ_US 500

/* Ends a series of reads if the time stands still: more reads than any chip makes in 1 ms */
#define TEST_TIME_READS_MAX 100000

typedef struct test_time_s {
    sc_handle_t schedule;
    rtos_task_t *task;
    RTOS_TASK_STACK_MODULE(TEST_TIME) task_stack;

    const int32_t *run;
    const int32_t *duration;
    const int32_t *off;

    /* Outputs */
    int32_t active;
    int32_t done;
    int32_t now_us;
    int32_t backs;
    int32_t step_us;
    int32_t step_off_us;
    int32_t offs;
    int32_t stops;
} test_time_t;

MD_STORAGE(test_time, test_time_t);

/* All interrupts, also those above the critical sections of the kernel, as that of the clock itself. The program for the
 * computer has none */
static inline void test_time_interrupts_disable(
    void)
{
#if defined(__arm__)
    __asm volatile("cpsid i" ::: "memory");
#endif
}

static inline void test_time_interrupts_enable(
    void)
{
#if defined(__arm__)
    __asm volatile("cpsie i" ::: "memory");
#endif
}

/**
 * Reads the time for a number of microseconds
 *
 * @param step raised to the longest step between two reads
 * @return false for a time that stands still
 */
static bool test_time_read(
    test_time_t *test,
    uint32_t us,
    int32_t *step)
{
    model_time_t start = model_time_now();
    model_time_t last = start;
    model_time_t now;
    uint32_t i;

    for (i = 0; i < TEST_TIME_READS_MAX; i++) {
        now = model_time_now();
        if (now.us < last.us) {
            test->backs++;
        } else if (model_time_elapsed_us(now, last) > (uint64_t) *step) {
            *step = (int32_t) model_time_elapsed_us(now, last);
        }
        last = now;
        if (now.us >= start.us && model_time_elapsed_us(now, start) >= us) {
            return true;
        }
    }
    return false;
}

static void test_time_trigger(
    test_time_t *test)
{
    test->now_us = (int32_t) (uint32_t) model_time_now().us;
    sc_trigger_handle(test->schedule);
}

static void test_time_measure(
    test_time_t *test,
    int32_t run)
{
    rtos_tick_t start = rtos_tick_count();
    rtos_tick_t duration = rtos_ms_to_ticks(*test->duration);
    uint32_t off = (uint32_t) *test->off;
    bool goes_on;

    test->backs = 0;
    test->step_us = 0;
    test->step_off_us = 0;
    test->offs = 0;
    test->stops = 0;
    test->active = run;
    while (rtos_tick_count() - start < duration) {
        (void) test_time_read(test, TEST_TIME_READ_US, &test->step_us);
        if (off > 0) {
            test_time_interrupts_disable();
            goes_on = test_time_read(test, off, &test->step_off_us);
            test_time_interrupts_enable();
            test->offs++;
            test->stops += !goes_on;
        }
        test_time_trigger(test);
        rtos_delay(rtos_ms_to_ticks(TEST_TIME_POLL_MS));
    }
    test->active = 0;
}

static void test_time_task(
    void *storage)
{
    test_time_t *test = storage;
    int32_t run;

    for (;;) {
        run = *test->run;
        if (run != test->done) {
            test_time_measure(test, run);
            test->done = run;
        }
        test_time_trigger(test);
        rtos_delay(rtos_ms_to_ticks(TEST_TIME_POLL_MS));
    }
}

int test_time_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    test_time_t *test = storage;
    sc_t *sched = args[TEST_TIME_ARG_SCHEDULE].sched;

    test->schedule = sc_get_handle(sched);
    if (sc_configure_source(sched, 1.0f / TEST_TIME_RATE_SCHEDULE) != 0) {
        return -1;
    }
    if (lk_register(
            md,
            name,
            &test->active,
            &test->done,
            &test->now_us,
            &test->backs,
            &test->step_us,
            &test->step_off_us,
            &test->offs,
            &test->stops) < 0) {
        return -1;
    }
    if (lk_request(args[TEST_TIME_ARG_RUN].name, LK_TYPE_INT, (const void **) &test->run) < 0 ||
        lk_request(args[TEST_TIME_ARG_DURATION].name, LK_TYPE_INT, (const void **) &test->duration) < 0 ||
        lk_request(args[TEST_TIME_ARG_OFF].name, LK_TYPE_INT, (const void **) &test->off) < 0) {
        return -1;
    }
    return RTOS_TASK_MODULE(TEST_TIME, name, &test->task, &test->task_stack, test_time_task, test);
}
