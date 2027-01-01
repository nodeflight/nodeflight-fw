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
 * Checks lib/stamp.c through permits and heartbeats: a reader that a renewal interrupts gets the state before or after
 * it. A task above the reader interrupts it at each tick, at any place in the read. The model time only goes on with
 * the renewals, so a busy computer changes no result. arming_test.c and heartbeat_test.c check a renewal that a reader
 * interrupts.
 */

#include "lib/arming.h"
#include "lib/heartbeat.h"

#include "integration/rtos.h"
#include "model_time_sim.h"

#include "greatest.h"
#include "lib/test/test_guard.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

/* Reads that a step of the writer interrupts */
#define STAMP_TEST_INTERRUPTED 500
/* Limit in real time for a writer that does not run */
#define STAMP_TEST_LIMIT_SEC 60
#define STAMP_TEST_AGE_MS    200
/* Stack in words and priority, above that of the reader */
#define STAMP_TEST_WRITER_TASK "writer", 256, 3

typedef enum {
    STAMP_TEST_RENEW,
    STAMP_TEST_REVOKE,
    /* No renewal for longer than the age */
    STAMP_TEST_STOP,
} stamp_test_step_t;

/* Renewals of a young, an expired and a revoked one */
static const stamp_test_step_t stamp_test_steps[] = {
    STAMP_TEST_RENEW,
    STAMP_TEST_RENEW,
    STAMP_TEST_REVOKE,
    STAMP_TEST_RENEW,
    STAMP_TEST_STOP,
};
#define STAMP_TEST_STEPS (sizeof(stamp_test_steps) / sizeof(stamp_test_steps[0]))

static TEST_GUARDED(arming_permit_t) stamp_test_permit;
static TEST_GUARDED(heartbeat_t) stamp_test_heartbeat;

/* Steps that are complete. The reader does not run during a step */
static volatile uint32_t stamp_test_count;

static bool stamp_test_is_young(
    uint32_t count)
{
    return count > 0 && stamp_test_steps[(count - 1) % STAMP_TEST_STEPS] == STAMP_TEST_RENEW;
}

static void stamp_test_writer(
    void *storage)
{
    for (;;) {
        stamp_test_step_t step = stamp_test_steps[stamp_test_count % STAMP_TEST_STEPS];
        /* A renewal comes late, but in time */
        uint32_t ms = (step == STAMP_TEST_STOP) ? STAMP_TEST_AGE_MS : STAMP_TEST_AGE_MS - 50;

        model_time_set((model_time_t) {.us = model_time_now().us + ms * UINT64_C(1000)});
        if (step == STAMP_TEST_RENEW) {
            arming_issue(&stamp_test_permit.value);
            heartbeat_issue(&stamp_test_heartbeat.value);
        } else if (step == STAMP_TEST_REVOKE) {
            arming_revoke(&stamp_test_permit.value);
            heartbeat_revoke(&stamp_test_heartbeat.value);
        }
        stamp_test_count++;
        rtos_delay(1);
    }
}

static bool stamp_test_read_permit(
    void)
{
    return arming_is_valid(&stamp_test_permit.value);
}

static bool stamp_test_read_heartbeat(
    void)
{
    return heartbeat_is_younger(&stamp_test_heartbeat.value, STAMP_TEST_AGE_MS);
}

/**
 * Reads until steps have interrupted enough reads, and compares each result with the states before and after
 *
 * @verifies nffwlib-data-3@1
 * @verifies nffwlib-fn-2@1
 */
TEST stamp_test_interrupted_reader(
    bool (*read)(void))
{
    const time_t end = time(NULL) + STAMP_TEST_LIMIT_SEC;
    int interrupted = 0;

    while (interrupted < STAMP_TEST_INTERRUPTED) {
        uint32_t before = stamp_test_count;
        bool young = read();
        uint32_t after = stamp_test_count;

        if (before == after) {
            ASSERT_EQ(stamp_test_is_young(before), young);
        } else if (after == before + 1) {
            ASSERT(young == stamp_test_is_young(before) || young == stamp_test_is_young(after));
            interrupted++;
        }
        ASSERTm("Writer does not run", time(NULL) < end);
    }
    ASSERT_GUARD(stamp_test_permit);
    ASSERT_GUARD(stamp_test_heartbeat);
    PASS();
}

SUITE(stamp_suite)
{
    greatest_set_test_suffix("permit");
    RUN_TESTp(stamp_test_interrupted_reader, stamp_test_read_permit);
    greatest_set_test_suffix("heartbeat");
    RUN_TESTp(stamp_test_interrupted_reader, stamp_test_read_heartbeat);
}

GREATEST_MAIN_DEFS();

static void stamp_test_task(
    void *storage)
{
    static RTOS_TASK_MEMORY(RTOS_TASK_STACK_WORDS(STAMP_TEST_WRITER_TASK)) writer;

    model_time_simulate();
    TEST_GUARD_SET(stamp_test_permit);
    TEST_GUARD_SET(stamp_test_heartbeat);
    arming_revoke(&stamp_test_permit.value);
    heartbeat_revoke(&stamp_test_heartbeat.value);
    rtos_task_create_system(NULL, &writer.tcb, writer.stack, stamp_test_writer, NULL, STAMP_TEST_WRITER_TASK);
    RUN_SUITE(stamp_suite);
    GREATEST_PRINT_REPORT();
    exit(greatest_all_passed() ? EXIT_SUCCESS : EXIT_FAILURE);
}

int main(
    int argc,
    char **argv)
{
    GREATEST_MAIN_BEGIN();

    rtos_init();
    RTOS_TASK_SYSTEM(MAIN, NULL, stamp_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
