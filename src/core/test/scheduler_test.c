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
 * Checks the taps of a schedule. The tests run in a task of the RTOS below the schedules, as the task that adds and
 * removes taps on a device: a trigger returns after the run.
 */

#include "core/scheduler.h"
#include "core/identity.h"
#include "integration/rtos.h"

#include "greatest.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The order of the calls: 'c' for a client, the name of a tap for a tap */
static char scheduler_test_calls[32];
static model_time_t scheduler_test_start;

static sc_t *scheduler_test_a;
static sc_t *scheduler_test_b;

static void scheduler_test_call(
    char c)
{
    size_t len = strlen(scheduler_test_calls);

    if (len < sizeof(scheduler_test_calls) - 1) {
        scheduler_test_calls[len] = c;
    }
}

static void scheduler_test_client_init(
    float period_sec,
    void *storage)
{
}

static void scheduler_test_client_run(
    void *storage)
{
    scheduler_test_call('c');
}

static void scheduler_test_tap_run(
    model_time_t start,
    void *storage)
{
    scheduler_test_start = start;
    scheduler_test_call(*(const char *) storage);
}

/*
 * Takes 3 ms of the clock of the execution time, from its own start. The time from the start argument on can be 1 us
 * more than the execution time: the schedule reads the model time first, and the clock can step before it reads that.
 */
static void scheduler_test_tap_slow(
    model_time_t start,
    void *storage)
{
    uint32_t begin = rtos_time_us();

    while (rtos_time_us() - begin < 3000) {
    }
}

/**
 * Runs a schedule once and returns the calls of the run
 */
static const char *scheduler_test_trigger(
    sc_t *sched)
{
    memset(scheduler_test_calls, 0, sizeof(scheduler_test_calls));
    sc_trigger(sched);
    return scheduler_test_calls;
}

TEST scheduler_test_tap_order(
    void)
{
    sc_tap_t x = {.run = scheduler_test_tap_run, .storage = "x"};
    model_time_t before;

    ASSERT_STR_EQ("cc", scheduler_test_trigger(scheduler_test_a));
    sc_add_tap(scheduler_test_a, &x);
    before = model_time_now();
    ASSERT_STR_EQ("ccx", scheduler_test_trigger(scheduler_test_a));
    ASSERT(before.us <= scheduler_test_start.us && scheduler_test_start.us <= model_time_now().us);
    /* The other schedule has no tap */
    ASSERT_STR_EQ("c", scheduler_test_trigger(scheduler_test_b));
    sc_remove_tap(scheduler_test_a, &x);
    ASSERT_STR_EQ("cc", scheduler_test_trigger(scheduler_test_a));
    PASS();
}

/* Removes the last, the middle and the first of three taps */
TEST scheduler_test_tap_remove(
    void)
{
    sc_tap_t taps[3] = {
        {.run = scheduler_test_tap_run, .storage = "x"},
        {.run = scheduler_test_tap_run, .storage = "y"},
        {.run = scheduler_test_tap_run, .storage = "z"},
    };
    int removed;
    int i;

    for (removed = 0; removed < 3; removed++) {
        for (i = 0; i < 3; i++) {
            sc_add_tap(scheduler_test_a, &taps[i]);
        }
        ASSERT_EQ(5, strlen(scheduler_test_trigger(scheduler_test_a)));
        sc_remove_tap(scheduler_test_a, &taps[removed]);
        scheduler_test_trigger(scheduler_test_a);
        ASSERT_EQ(4, strlen(scheduler_test_calls));
        for (i = 0; i < 3; i++) {
            ASSERT_EQ(i != removed, strchr(scheduler_test_calls, *(const char *) taps[i].storage) != NULL);
        }
        for (i = 0; i < 3; i++) {
            if (i != removed) {
                sc_remove_tap(scheduler_test_a, &taps[i]);
            }
        }
        ASSERT_STR_EQ("cc", scheduler_test_trigger(scheduler_test_a));
    }
    PASS();
}

TEST scheduler_test_tap_move(
    void)
{
    sc_tap_t x = {.run = scheduler_test_tap_run, .storage = "x"};
    sc_tap_t y = {.run = scheduler_test_tap_run, .storage = "y"};

    sc_add_tap(scheduler_test_a, &x);
    sc_add_tap(scheduler_test_b, &y);
    sc_remove_tap(scheduler_test_a, &x);
    sc_add_tap(scheduler_test_b, &x);
    ASSERT_STR_EQ("cc", scheduler_test_trigger(scheduler_test_a));
    ASSERT_EQ(3, strlen(scheduler_test_trigger(scheduler_test_b)));
    sc_remove_tap(scheduler_test_b, &y);
    ASSERT_STR_EQ("cx", scheduler_test_trigger(scheduler_test_b));
    sc_remove_tap(scheduler_test_b, &x);
    PASS();
}

/* The load of a tap shows in the execution time of the schedule */
TEST scheduler_test_tap_exec_time(
    void)
{
    sc_tap_t slow = {.run = scheduler_test_tap_slow};
    sc_timing_t timing;

    sc_add_tap(scheduler_test_a, &slow);
    sc_trigger(scheduler_test_a);
    sc_remove_tap(scheduler_test_a, &slow);
    sc_get_timing(scheduler_test_a, &timing);
    ASSERT_GTE(timing.exec_last_us, 3000);
    PASS();
}

TEST scheduler_test_period(
    void)
{
    ASSERT_EQ(0.001f, sc_get_period(scheduler_test_a));
    /* Defined, without a source */
    ASSERT_EQ(0.0f, sc_get_period(sc_define("none", 0)));
    PASS();
}

SUITE(scheduler_test_taps)
{
    RUN_TEST(scheduler_test_tap_order);
    RUN_TEST(scheduler_test_tap_remove);
    RUN_TEST(scheduler_test_tap_move);
    RUN_TEST(scheduler_test_tap_exec_time);
    RUN_TEST(scheduler_test_period);
}

GREATEST_MAIN_DEFS();

static void scheduler_test_task(
    void *storage)
{
    static sc_client_t clients[3];
    char reason[IDENTITY_REASON_SIZE];

    scheduler_test_a = sc_define("a", 0);
    scheduler_test_b = sc_define("b", 3);
    sc_configure_source(scheduler_test_a, 0.001f);
    sc_configure_source(scheduler_test_b, 0.002f);
    sc_register_client(scheduler_test_a, &clients[0], scheduler_test_client_init, scheduler_test_client_run, NULL);
    sc_register_client(scheduler_test_a, &clients[1], scheduler_test_client_init, scheduler_test_client_run, NULL);
    sc_register_client(scheduler_test_b, &clients[2], scheduler_test_client_init, scheduler_test_client_run, NULL);
    if (sc_start(reason) < 0) {
        fprintf(stderr, "[test error]: Cannot start schedules: %s\n", reason);
        exit(EXIT_FAILURE);
    }

    RUN_SUITE(scheduler_test_taps);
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
    RTOS_TASK_SYSTEM(MAIN, NULL, scheduler_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
