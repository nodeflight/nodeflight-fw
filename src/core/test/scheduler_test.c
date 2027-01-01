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
 * Checks the taps of a schedule and the schedules that follow it, and that the table of the timing and the start hold no
 * lock while the log is full. The tests run in a task of the RTOS below the schedules, as the task that adds and removes
 * taps on a device: a trigger returns after the run.
 */

#include "core/scheduler.h"
#include "core/identity.h"
#include "core/log.h"
#include "core/test/test_fault.h"
#include "integration/heap.h"
#include "integration/rtos.h"
#include "integration/sys_allocation.h"

#include "greatest.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The order of the calls: 'c' for a client, the letter of its storage for a tap, an observer or a client with a letter */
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

static void scheduler_test_letter_run(
    void *storage)
{
    scheduler_test_call(*(const char *) storage);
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

/* The trigger for a driver starts one run, as sc_trigger() */
TEST scheduler_test_event(
    void)
{
    sc_trigger_t trigger = sc_get_trigger(scheduler_test_a);
    sc_timing_t before;
    sc_timing_t after;

    sc_get_timing(scheduler_test_a, &before);
    rtos_task_notify_count(trigger.task, RTOS_NOTIFY_EVENT);
    sc_get_timing(scheduler_test_a, &after);
    ASSERT_EQ(before.runs + 1, after.runs);
    PASS();
}

/* The handle for a module starts one run, as sc_trigger() */
TEST scheduler_test_handle(
    void)
{
    sc_timing_t before;
    sc_timing_t after;

    ASSERT_EQ(0, sc_get_handle(NULL).index);
    ASSERT(sc_get_handle(scheduler_test_a).index != sc_get_handle(scheduler_test_b).index);
    sc_get_timing(scheduler_test_a, &before);
    sc_trigger_handle(sc_get_handle(scheduler_test_a));
    sc_get_timing(scheduler_test_a, &after);
    ASSERT_EQ(before.runs + 1, after.runs);
    PASS();
}

/* @verifies nffwmgt-val-1@1 */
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

/* A module cannot reach the entry: it is not in the memory of the stage */
TEST scheduler_test_client_memory(
    void)
{
    const uint8_t *end = heap_get_stage_end();

    ASSERT_EQ(0, sc_register_client(scheduler_test_b, scheduler_test_client_init, scheduler_test_client_run, NULL));
    ASSERT_EQ(end, heap_get_stage_end());
    PASS();
}

/* A run: the clients, the observers, the taps, then the schedules that follow, here of a higher priority */
TEST scheduler_test_follow(
    void)
{
    sc_tap_t x = {.run = scheduler_test_tap_run, .storage = "x"};
    char reason[IDENTITY_REASON_SIZE];
    sc_t *half = sc_define("half", 5);
    sc_t *third = sc_define("third", 5);
    sc_timing_t timing;

    ASSERT_EQ(0, sc_follow(half, scheduler_test_a, 2));
    ASSERT_EQ(0, sc_follow(third, scheduler_test_a, 3));
    ASSERT_EQ(2 * sc_get_period(scheduler_test_a), sc_get_period(half));
    ASSERT_EQ(0, sc_register_client(half, scheduler_test_client_init, scheduler_test_letter_run, "h"));
    ASSERT_EQ(0, sc_register_client(third, scheduler_test_client_init, scheduler_test_letter_run, "t"));
    ASSERT_EQ(0, sc_register_observer(scheduler_test_a, scheduler_test_client_init, scheduler_test_letter_run, "o"));
    sc_add_tap(scheduler_test_a, &x);

    /* Before the start, the source does not count, and the observer does not run */
    ASSERT_STR_EQ("ccx", scheduler_test_trigger(scheduler_test_a));
    ASSERT_EQ(0, sc_start(reason));
    ASSERT_STR_EQ("ccox", scheduler_test_trigger(scheduler_test_a));
    ASSERT_STR_EQ("ccoxh", scheduler_test_trigger(scheduler_test_a));
    ASSERT_STR_EQ("ccoxt", scheduler_test_trigger(scheduler_test_a));
    ASSERT_STR_EQ("ccoxh", scheduler_test_trigger(scheduler_test_a));
    ASSERT_STR_EQ("ccox", scheduler_test_trigger(scheduler_test_a));
    /* Both are due, in the order of the calls */
    ASSERT_STR_EQ("ccoxht", scheduler_test_trigger(scheduler_test_a));
    sc_get_timing(half, &timing);
    ASSERT_EQ(3, timing.runs);
    sc_remove_tap(scheduler_test_a, &x);
    PASS();
}

/* Signals that a run gives its own schedule, in its first run only */
typedef struct {
    sc_t *sched;
    int signals;
    int runs;
} scheduler_test_late_t;

static void scheduler_test_late_run(
    void *storage)
{
    scheduler_test_late_t *late = storage;
    int i;

    late->runs++;
    for (i = 0; late->runs == 1 && i < late->signals; i++) {
        sc_trigger(late->sched);
    }
}

/**
 * The source signals several times during a run: one more run, and none without a signal
 *
 * @verifies nffwplt-sch-3@1
 */
TEST scheduler_test_late(
    void)
{
    static const int signals[] = {0, 1, 2, 10};
    static scheduler_test_late_t late;
    char reason[IDENTITY_REASON_SIZE];
    size_t i;

    late.sched = sc_define("late", 2);
    ASSERT_EQ(0, sc_configure_source(late.sched, 0.001f));
    ASSERT_EQ(0, sc_register_client(late.sched, scheduler_test_client_init, scheduler_test_late_run, &late));
    ASSERT_EQ(0, sc_start(reason));
    for (i = 0; i < sizeof(signals) / sizeof(signals[0]); i++) {
        late.signals = signals[i];
        late.runs = 0;
        sc_trigger(late.sched);
        rtos_delay(20);
        ASSERT_EQ(signals[i] == 0 ? 1 : 2, late.runs);
    }
    PASS();
}

/* The values of the first and the last node of a schedule, and the pairs that the following ones read */
typedef struct {
    int first;
    int last;
    /* By the divisor of the follower: its runs, and those with values of two runs or of the wrong run */
    int runs[4];
    int wrong[4];
} scheduler_test_values_t;

static scheduler_test_values_t scheduler_test_values;

static void scheduler_test_first_run(
    void *storage)
{
    scheduler_test_values.first++;
}

static void scheduler_test_last_run(
    void *storage)
{
    /* Time for a following schedule of a higher priority to run between both */
    rtos_delay(2);
    scheduler_test_values.last++;
}

static void scheduler_test_reader_run(
    void *storage)
{
    const int divisor = (int) (intptr_t) storage;
    const int run = ++scheduler_test_values.runs[divisor];

    if (scheduler_test_values.first != run * divisor || scheduler_test_values.last != run * divisor) {
        scheduler_test_values.wrong[divisor]++;
    }
}

/**
 * Schedules of a higher priority follow each run, each second and each third one: they read the values that the first
 * and the last node have written in that run
 *
 * @verifies nffwplt-sch-4@1
 */
TEST scheduler_test_follow_values(
    void)
{
    static const char *const names[] = {"", "each", "second", "third_run"};
    sc_t *source = sc_define("source", 0);
    char reason[IDENTITY_REASON_SIZE];
    int divisor;
    int i;

    ASSERT_EQ(0, sc_configure_source(source, 0.01f));
    ASSERT_EQ(0, sc_register_client(source, scheduler_test_client_init, scheduler_test_first_run, NULL));
    ASSERT_EQ(0, sc_register_client(source, scheduler_test_client_init, scheduler_test_last_run, NULL));
    for (divisor = 1; divisor <= 3; divisor++) {
        sc_t *follower = sc_define(names[divisor], 4 + divisor);

        ASSERT_EQ(0, sc_follow(follower, source, divisor));
        ASSERT_EQ(
            0,
            sc_register_client(
                follower, scheduler_test_client_init, scheduler_test_reader_run, (void *) (intptr_t) divisor));
    }
    ASSERT_EQ(0, sc_start(reason));
    for (i = 0; i < 12; i++) {
        sc_trigger(source);
        while (scheduler_test_values.last != i + 1) {
            rtos_delay(1);
        }
    }
    rtos_delay(5);
    for (divisor = 1; divisor <= 3; divisor++) {
        ASSERT_EQ(12 / divisor, scheduler_test_values.runs[divisor]);
        ASSERT_EQ(0, scheduler_test_values.wrong[divisor]);
    }
    PASS();
}

/* One schedule calculates until the source has given the signal for the other one */
typedef struct {
    sc_t *scheds[SYS_ALLOCATION_SC_PRIORITY_COUNT];
    /* By priority */
    int busy;
    int started;
    volatile bool is_busy;
    volatile bool is_signalled;
    volatile int started_runs;
    /* The runs of the started schedule when the calculation goes on after the signal */
    int runs_at_signal;
} scheduler_test_pair_t;

static scheduler_test_pair_t scheduler_test_pair;

static void scheduler_test_pair_run(
    void *storage)
{
    scheduler_test_pair_t *pair = &scheduler_test_pair;
    const int priority = (int) (intptr_t) storage;

    if (priority == pair->started) {
        pair->started_runs++;
    } else {
        pair->is_busy = true;
        /* Gives the processor to no other task, which has to take it */
        while (!pair->is_signalled) {
        }
        pair->runs_at_signal = pair->started_runs;
    }
}

/* In place of the interrupt of a source: above all schedules, and woken by the tick in the middle of a calculation */
static void scheduler_test_source_task(
    void *storage)
{
    scheduler_test_pair_t *pair = storage;
    uint32_t value;

    for (;;) {
        rtos_task_notify_wait(RTOS_NOTIFY_EVENT, UINT32_MAX, &value, RTOS_WAIT_FOREVER);
        while (!pair->is_busy) {
            rtos_delay(1);
        }
        sc_trigger(pair->scheds[pair->started]);
        pair->is_signalled = true;
    }
}

/**
 * Each pair of priorities: a schedule that its source starts has finished before the running one goes on, only if its
 * priority is higher. The order decides, and no time: a slow computer delays all of it
 *
 * @verifies nffwplt-sch-5@1
 */
TEST scheduler_test_interrupt(
    void)
{
    static const char *const names[SYS_ALLOCATION_SC_PRIORITY_COUNT] = {"p0", "p1", "p2", "p3", "p4", "p5", "p6", "p7"};
    static RTOS_TASK_MEMORY(1024) memory;
    scheduler_test_pair_t *pair = &scheduler_test_pair;
    char reason[IDENTITY_REASON_SIZE];
    rtos_task_t *source;
    int i;

    for (i = 0; i < SYS_ALLOCATION_SC_PRIORITY_COUNT; i++) {
        pair->scheds[i] = sc_define(names[i], i);
        ASSERT(pair->scheds[i] != NULL);
        ASSERT_EQ(0, sc_configure_source(pair->scheds[i], 0.001f));
        ASSERT_EQ(
            0,
            sc_register_client(
                pair->scheds[i], scheduler_test_client_init, scheduler_test_pair_run, (void *) (intptr_t) i));
    }
    ASSERT_EQ(0, sc_start(reason));
    rtos_task_create_system(
        &source,
        &memory.tcb,
        memory.stack,
        scheduler_test_source_task,
        pair,
        "source",
        1024,
        SYS_ALLOCATION_SENSOR_PRIORITY);

    for (pair->busy = 0; pair->busy < SYS_ALLOCATION_SC_PRIORITY_COUNT; pair->busy++) {
        for (pair->started = 0; pair->started < SYS_ALLOCATION_SC_PRIORITY_COUNT; pair->started++) {
            if (pair->started == pair->busy) {
                continue;
            }
            pair->is_busy = false;
            pair->is_signalled = false;
            pair->started_runs = 0;
            rtos_task_notify(source, RTOS_NOTIFY_EVENT, 1);
            /* Returns after both runs, as the test task is below all schedules */
            sc_trigger(pair->scheds[pair->busy]);
            ASSERT_EQ(pair->started > pair->busy ? 1 : 0, pair->runs_at_signal);
            ASSERT_EQ(1, pair->started_runs);
        }
    }
    PASS();
}

/* Triggers its schedule as often as the storage says, in the next run only */
static void scheduler_test_busy_run(
    void *storage)
{
    int *triggers = storage;

    scheduler_test_call('b');
    for (; *triggers > 0; (*triggers)--) {
        sc_trigger(sc_get("busy"));
    }
}

/**
 * One trigger waits for the end of a run. Each further one loses a run, which is one fault for all of them
 *
 * @verifies nffwplt-rep-4@1
 */
TEST scheduler_test_lost(
    void)
{
    static int triggers;
    char reason[IDENTITY_REASON_SIZE];
    sc_t *sched = sc_define("busy", 3);
    int i;

    ASSERT(sched != NULL);
    ASSERT_EQ(0, sc_configure_source(sched, 0.001f));
    ASSERT_EQ(0, sc_register_client(sched, scheduler_test_client_init, scheduler_test_busy_run, &triggers));
    /* Before the start, no run is lost. The task does not run in between */
    vTaskSuspendAll();
    for (i = 0; i < 3; i++) {
        sc_trigger(sched);
    }
    xTaskResumeAll();
    ASSERT_EQ(0, sc_start(reason));
    ASSERT_STR_EQ("b", scheduler_test_trigger(sched));
    ASSERT_EQ(0, fault_monitor_test_count("sch.lost", "busy"));

    triggers = 1;
    ASSERT_STR_EQ("bb", scheduler_test_trigger(sched));
    ASSERT_EQ(0, fault_monitor_test_count("sch.lost", "busy"));
    triggers = 2;
    ASSERT_STR_EQ("bb", scheduler_test_trigger(sched));
    ASSERT_EQ(1, fault_monitor_test_count("sch.lost", "busy"));
    triggers = 10;
    ASSERT_STR_EQ("bb", scheduler_test_trigger(sched));
    ASSERT_EQ(2, fault_monitor_test_count("sch.lost", "busy"));
    ASSERT_STR_EQ("b", scheduler_test_trigger(sched));
    ASSERT_EQ(2, fault_monitor_test_count("sch.lost", "busy"));
    PASS();
}

SUITE(scheduler_test_taps)
{
    RUN_TEST(scheduler_test_event);
    RUN_TEST(scheduler_test_handle);
    RUN_TEST(scheduler_test_tap_order);
    RUN_TEST(scheduler_test_tap_remove);
    RUN_TEST(scheduler_test_tap_move);
    RUN_TEST(scheduler_test_tap_exec_time);
    RUN_TEST(scheduler_test_follow);
    RUN_TEST(scheduler_test_lost);
    /* Last: its schedule without a source ends every later start */
    RUN_TEST(scheduler_test_period);
    RUN_TEST(scheduler_test_client_memory);
}

/* After the test of the table, which has a line for each schedule. A schedule without a source would end their start */
SUITE(scheduler_test_signals)
{
    RUN_TEST(scheduler_test_late);
    RUN_TEST(scheduler_test_follow_values);
    RUN_TEST(scheduler_test_interrupt);
}

/* Above the test task, so each runs until it waits */
#define SCHEDULER_TEST_TASK_PRIORITY    2
#define SCHEDULER_TEST_TASK_STACK_WORDS 1024

#define SCHEDULER_TEST_TIMEOUT_MS 1000

typedef RTOS_TASK_MEMORY(SCHEDULER_TEST_TASK_STACK_WORDS) scheduler_test_task_memory_t;

static rtos_task_t *scheduler_test_main;
static rtos_task_t *scheduler_test_log_task;
static rtos_task_t *scheduler_test_reader;
/* Of log.c: the task that may wait for the log, here the one that prints or starts */
extern rtos_task_t *log_waiter;
/* The names in the lines of the table, in order, each with a space after it */
static char scheduler_test_table[64];
static volatile bool scheduler_test_table_done;
static volatile bool scheduler_test_started;

/* Holds the log task at each line until a notification, as NFCP does while another task has the transmission */
static void scheduler_test_log_handler(
    rtos_task_t *task,
    rtos_tick_t tick,
    const char *message,
    void *storage)
{
    size_t len = strlen(scheduler_test_table);
    uint32_t value;

    scheduler_test_log_task = rtos_task_current();
    rtos_task_notify_wait(RTOS_NOTIFY_EVENT, UINT32_MAX, &value, RTOS_WAIT_FOREVER);
    if (strcmp(message, "fill") != 0) {
        snprintf(
            &scheduler_test_table[len],
            sizeof(scheduler_test_table) - len,
            "%.*s ",
            (int) strcspn(message, " "),
            message);
    }
}

static void scheduler_test_print_task(
    void *storage)
{
    log_waiter = rtos_task_current();
    sc_log_timing();
    scheduler_test_table_done = true;
    rtos_task_suspend_self();
}

/* Reads a schedule at each notification, as NFCP does, and notifies the test task after it */
static void scheduler_test_read_task(
    void *storage)
{
    uint32_t value;

    for (;;) {
        rtos_task_notify_wait(RTOS_NOTIFY_EVENT, UINT32_MAX, &value, RTOS_WAIT_FOREVER);
        sc_get_by_index(0);
        rtos_task_notify(scheduler_test_main, RTOS_NOTIFY_EVENT, 1);
    }
}

/* Fills the log: the queue, the line that the log task holds, and those that it passes before that one */
static void scheduler_test_fill_log(
    int passed)
{
    int i;

    log_waiter = rtos_task_current();
    for (i = 0; i < LOG_QUEUE_LEN + 1 + passed; i++) {
        log_synced_println("fill");
    }
}

/* The schedules stay readable while the table waits for the log, at each of its lines */
TEST scheduler_test_table_full_log(
    void)
{
    static log_output_t output;
    static scheduler_test_task_memory_t print_memory;
    static scheduler_test_task_memory_t read_memory;
    uint32_t value;
    int waits = 0;
    int i;

    scheduler_test_main = rtos_task_current();
    log_register(&output, scheduler_test_log_handler, NULL);
    scheduler_test_fill_log(0);

    rtos_task_create_system(
        &scheduler_test_reader,
        &read_memory.tcb,
        read_memory.stack,
        scheduler_test_read_task,
        NULL,
        "read",
        SCHEDULER_TEST_TASK_STACK_WORDS,
        SCHEDULER_TEST_TASK_PRIORITY);
    rtos_task_create_system(
        NULL,
        &print_memory.tcb,
        print_memory.stack,
        scheduler_test_print_task,
        NULL,
        "print",
        SCHEDULER_TEST_TASK_STACK_WORDS,
        SCHEDULER_TEST_TASK_PRIORITY);

    while (!scheduler_test_table_done) {
        waits++;
        rtos_task_notify(scheduler_test_reader, RTOS_NOTIFY_EVENT, 1);
        ASSERT(
            rtos_task_notify_wait(RTOS_NOTIFY_EVENT, UINT32_MAX, &value, rtos_ms_to_ticks(SCHEDULER_TEST_TIMEOUT_MS)));
        /* Room for one line */
        rtos_task_notify(scheduler_test_log_task, RTOS_NOTIFY_EVENT, 1);
    }
    /* The head of the table and one line for each schedule, each of which found the log full */
    ASSERT_EQ(1 + sc_get_count(), waits);

    for (i = 0; i < 32; i++) {
        rtos_task_notify(scheduler_test_log_task, RTOS_NOTIFY_EVENT, 1);
    }
    ASSERT_STR_EQ("....schedule none busy third half b a ", scheduler_test_table);
    PASS();
}

static void scheduler_test_log_init(
    float period_sec,
    void *storage)
{
    log_synced_println("init");
}

static void scheduler_test_start_task(
    void *storage)
{
    char reason[IDENTITY_REASON_SIZE];

    log_waiter = rtos_task_current();
    RTOS_ASSERT(sc_register_client(scheduler_test_a, scheduler_test_log_init, scheduler_test_client_run, NULL) == 0);
    /* A schedule without a source ends the start before the init */
    sc_configure_source(sc_get("none"), 0.001f);
    scheduler_test_started = sc_start(reason) == 0;
    rtos_task_suspend_self();
}

/* The schedules stay readable while the init of a client waits for the log */
TEST scheduler_test_start_full_log(
    void)
{
    static scheduler_test_task_memory_t start_memory;
    uint32_t value;

    /* The last notification of the test before still waits */
    scheduler_test_fill_log(1);
    rtos_task_create_system(
        NULL,
        &start_memory.tcb,
        start_memory.stack,
        scheduler_test_start_task,
        NULL,
        "start",
        SCHEDULER_TEST_TASK_STACK_WORDS,
        SCHEDULER_TEST_TASK_PRIORITY);

    ASSERT_FALSE(scheduler_test_started);
    rtos_task_notify(scheduler_test_reader, RTOS_NOTIFY_EVENT, 1);
    ASSERT(rtos_task_notify_wait(RTOS_NOTIFY_EVENT, UINT32_MAX, &value, rtos_ms_to_ticks(SCHEDULER_TEST_TIMEOUT_MS)));
    ASSERT_FALSE(scheduler_test_started);

    /* Room for the line */
    rtos_task_notify(scheduler_test_log_task, RTOS_NOTIFY_EVENT, 1);
    ASSERT(scheduler_test_started);
    PASS();
}

SUITE(scheduler_test_log)
{
    RUN_TEST(scheduler_test_table_full_log);
    RUN_TEST(scheduler_test_start_full_log);
}

GREATEST_MAIN_DEFS();

static void scheduler_test_task(
    void *storage)
{
    char reason[IDENTITY_REASON_SIZE];

    log_init();
    scheduler_test_a = sc_define("a", 0);
    scheduler_test_b = sc_define("b", 3);
    sc_configure_source(scheduler_test_a, 0.001f);
    sc_configure_source(scheduler_test_b, 0.002f);
    RTOS_ASSERT(sc_register_client(scheduler_test_a, scheduler_test_client_init, scheduler_test_client_run, NULL) == 0);
    RTOS_ASSERT(sc_register_client(scheduler_test_a, scheduler_test_client_init, scheduler_test_client_run, NULL) == 0);
    RTOS_ASSERT(sc_register_client(scheduler_test_b, scheduler_test_client_init, scheduler_test_client_run, NULL) == 0);
    if (sc_start(reason) < 0) {
        fprintf(stderr, "[test error]: Cannot start schedules: %s\n", reason);
        exit(EXIT_FAILURE);
    }

    RUN_SUITE(scheduler_test_taps);
    RUN_SUITE(scheduler_test_log);
    RUN_SUITE(scheduler_test_signals);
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
