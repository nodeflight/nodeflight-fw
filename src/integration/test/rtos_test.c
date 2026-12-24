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
 * Checks that the task notifications of integration/rtos.h keep the waiter kinds apart: a notification of one kind
 * neither ends nor clears a wait of another, and stays pending for a wait of its own kind. The tests run in a task of
 * the RTOS; a notifier task of higher priority notifies the test task while it waits. Elapsed times are checked as
 * lower bounds only, which the kernel guarantees on a loaded host as well.
 */

#include "integration/rtos.h"

#include "greatest.h"

#include <stdio.h>
#include <stdlib.h>

/* Above the test task, so the notifier runs as soon as it is created and the test task waits after its delay */
#define RTOS_TEST_NOTIFIER_PRIORITY    2
#define RTOS_TEST_NOTIFIER_STACK_WORDS 1024

#define RTOS_TEST_TIMEOUT_TICKS        20
#define RTOS_TEST_DELAY_TICKS          5

typedef struct rtos_test_notifier_s rtos_test_notifier_t;

struct rtos_test_notifier_s {
    rtos_task_t *target;
    rtos_notify_t kind;
    uint32_t bits;
};

/* Read by a notifier task once, right after its creation */
static rtos_test_notifier_t rtos_test_notifier;

static void rtos_test_notifier_task(
    void *storage)
{
    const rtos_test_notifier_t *notifier = storage;

    rtos_delay(RTOS_TEST_DELAY_TICKS);
    rtos_task_notify(notifier->target, notifier->kind, notifier->bits);
    rtos_task_suspend_self();
}

/* Notifies the calling task after RTOS_TEST_DELAY_TICKS, from a task of its own */
static void rtos_test_notify_later(
    rtos_notify_t kind,
    uint32_t bits)
{
    rtos_test_notifier = (rtos_test_notifier_t) {
        .target = rtos_task_current(),
        .kind = kind,
        .bits = bits
    };
    rtos_task_create_system(NULL, rtos_test_notifier_task, &rtos_test_notifier, "notifier",
        RTOS_TEST_NOTIFIER_STACK_WORDS, RTOS_TEST_NOTIFIER_PRIORITY);
}

/* A notification of RX does not end a wait of JOB, as one of usb_vcp ended the wait for an SD job */
TEST rtos_test_other_kind_does_not_end_wait(
    void)
{
    uint32_t value = 0;
    rtos_tick_t start = rtos_tick_count();

    rtos_test_notify_later(RTOS_NOTIFY_RX, 0x5);
    ASSERT_FALSE(rtos_task_notify_wait(RTOS_NOTIFY_JOB, UINT32_MAX, &value, RTOS_TEST_TIMEOUT_TICKS));
    ASSERT_EQ_FMT(0u, value, "0x%x");
    ASSERT(rtos_tick_count() - start >= RTOS_TEST_TIMEOUT_TICKS);

    /* The RX notification stays pending, with its bits, for the RX waiter */
    ASSERT(rtos_task_notify_wait(RTOS_NOTIFY_RX, UINT32_MAX, &value, 0));
    ASSERT_EQ_FMT(0x5u, value, "0x%x");
    ASSERT_FALSE(rtos_task_notify_wait(RTOS_NOTIFY_RX, UINT32_MAX, &value, 0));
    PASS();
}

/* A pending EVENT notification does not end a wait of DRIVER early, and that wait does not take or clear it */
TEST rtos_test_wait_leaves_other_kind(
    void)
{
    uint32_t value = 0;
    rtos_tick_t start;

    rtos_task_notify(rtos_task_current(), RTOS_NOTIFY_EVENT, 0x3);

    start = rtos_tick_count();
    rtos_test_notify_later(RTOS_NOTIFY_DRIVER, 0x8);
    ASSERT(rtos_task_notify_wait(RTOS_NOTIFY_DRIVER, UINT32_MAX, &value, RTOS_WAIT_FOREVER));
    ASSERT_EQ_FMT(0x8u, value, "0x%x");
    ASSERT(rtos_tick_count() - start >= RTOS_TEST_DELAY_TICKS);

    ASSERT(rtos_task_notify_wait(RTOS_NOTIFY_EVENT, UINT32_MAX, &value, 0));
    ASSERT_EQ_FMT(0x3u, value, "0x%x");
    ASSERT_FALSE(rtos_task_notify_wait(RTOS_NOTIFY_EVENT, UINT32_MAX, &value, 0));
    PASS();
}

/* Clearing the bits of one kind leaves the bits of another, and the pending state of both */
TEST rtos_test_clear_leaves_other_kind(
    void)
{
    uint32_t value = 0;

    rtos_task_notify(rtos_task_current(), RTOS_NOTIFY_EVENT, 0x1);
    rtos_task_notify(rtos_task_current(), RTOS_NOTIFY_JOB, 0x1);
    rtos_task_notify_clear(RTOS_NOTIFY_JOB, UINT32_MAX);

    ASSERT(rtos_task_notify_wait(RTOS_NOTIFY_EVENT, UINT32_MAX, &value, 0));
    ASSERT_EQ_FMT(0x1u, value, "0x%x");
    ASSERT(rtos_task_notify_wait(RTOS_NOTIFY_JOB, UINT32_MAX, &value, 0));
    ASSERT_EQ_FMT(0u, value, "0x%x");
    PASS();
}

SUITE(rtos_notify)
{
    RUN_TEST(rtos_test_other_kind_does_not_end_wait);
    RUN_TEST(rtos_test_wait_leaves_other_kind);
    RUN_TEST(rtos_test_clear_leaves_other_kind);
}

GREATEST_MAIN_DEFS();

static void rtos_test_task(
    void *storage)
{
    RUN_SUITE(rtos_notify);
    GREATEST_PRINT_REPORT();
    exit(greatest_all_passed() ? EXIT_SUCCESS : EXIT_FAILURE);
}

int main(
    int argc,
    char **argv)
{
    GREATEST_MAIN_BEGIN();

    rtos_init();
    RTOS_TASK_SYSTEM(MAIN, NULL, rtos_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
