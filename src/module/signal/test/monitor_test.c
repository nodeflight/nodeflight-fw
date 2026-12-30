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
 * Checks print_f through a configuration: the input is a parameter written between the runs of a schedule, the lines
 * are captured by a log handler. The tests run in a task of the RTOS, as the schedule and the log run in tasks.
 */

#include "core/scheduler.h"
#include "core/module.h"
#include "core/identity.h"
#include "core/link.h"
#include "core/log.h"
#include "core/param.h"
#include "core/test/test_disk.h"

#include "integration/rtos.h"

#include "greatest.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MONITOR_TEST_WAIT_TICKS  20
#define MONITOR_TEST_LOG_LINES   16
#define MONITOR_TEST_STALL_TICKS 500

/* The lines of the log since the last clear, written by the log task */
static char monitor_test_log[MONITOR_TEST_LOG_LINES][LOG_MAX_LEN + 1];
static volatile int monitor_test_log_count;
/* Set, the handler holds the log task for MONITOR_TEST_STALL_TICKS on the next line, as a stalled output would */
static volatile bool monitor_test_stall;

static sc_t *monitor_test_sched;
static uint32_t monitor_test_runs;

static void monitor_test_log_handler(
    rtos_task_t *task,
    rtos_tick_t tick,
    const char *message,
    void *storage)
{
    if (monitor_test_stall) {
        monitor_test_stall = false;
        rtos_delay(MONITOR_TEST_STALL_TICKS);
    }
    if (monitor_test_log_count < MONITOR_TEST_LOG_LINES) {
        snprintf(monitor_test_log[monitor_test_log_count], sizeof(monitor_test_log[0]), "%s", message);
        monitor_test_log_count++;
    }
}

/**
 * Loads a stage with the schedule `<stage>_s`, the parameter `v` as input and the line `mod <inst> print_f <stage>_s @v
 * <every>`; returns the result of the load
 *
 * The schedule is its own source with a decimation factor the test never reaches: only the test triggers it.
 */
static int monitor_test_load(
    const char *stage,
    const char *inst,
    const char *every)
{
    char cfg[256];
    char name[32];
    char reason[IDENTITY_REASON_SIZE];

    snprintf(
        cfg,
        sizeof(cfg),
        "begin %s 0.1\n"
        "sch %s_s 0\n"
        "mod - sch_decim %s_s %s_s 2000000000 1000\n"
        "var v float 0\n"
        "mod %s print_f %s_s @v %s\n"
        "end %s\n",
        stage,
        stage,
        stage,
        stage,
        inst,
        stage,
        every,
        stage);
    if (test_disk_load(cfg, strlen(cfg)) < 0 || lk_connect(reason) < 0) {
        return -1;
    }
    snprintf(name, sizeof(name), "%s_s", stage);
    monitor_test_sched = sc_get(name);
    monitor_test_runs = 0;
    rtos_delay(MONITOR_TEST_WAIT_TICKS);
    monitor_test_log_count = 0;
    return monitor_test_sched != NULL ? 0 : -1;
}

/**
 * Writes the input through its pointer, as parameters refuse a NaN, runs the schedule once and waits for the run and
 * the log
 */
static bool monitor_test_run(
    float in)
{
    sc_timing_t timing;

    *(float *) param_get_value_ptr(param_get("v")) = in;
    sc_trigger(monitor_test_sched);
    rtos_delay(MONITOR_TEST_WAIT_TICKS);
    sc_get_timing(monitor_test_sched, &timing);
    monitor_test_runs++;
    return timing.runs == monitor_test_runs;
}

/* A line on runs 1, 4 and 7 of every 3 */
TEST monitor_test_every(
    void)
{
    ASSERT_EQ(0, monitor_test_load("p1", "p", "3"));
    ASSERT(monitor_test_run(1.5f));
    ASSERT(monitor_test_run(2.0f));
    ASSERT(monitor_test_run(3.0f));
    ASSERT(monitor_test_run(-2.25f));
    ASSERT(monitor_test_run(5.0f));
    ASSERT(monitor_test_run(6.0f));
    ASSERT(monitor_test_run(7.0f));
    ASSERT(monitor_test_run(8.0f));
    ASSERT_EQ(3, monitor_test_log_count);
    ASSERT_STR_EQ("p 1.500", monitor_test_log[0]);
    ASSERT_STR_EQ("p -2.250", monitor_test_log[1]);
    ASSERT_STR_EQ("p 7.000", monitor_test_log[2]);
    PASS();
}

/* Rounding to 3 decimals, the carry into the integer part, the sign of a value that rounds to 0, the limits */
TEST monitor_test_format(
    void)
{
    static const struct {
        float in;
        const char *line;
    } cases[] = {
        {0.0f, "- 0.000"},
        {-0.0004f, "- 0.000"},
        {-0.0006f, "- -0.001"},
        {0.9996f, "- 1.000"},
        {-1.0f, "- -1.000"},
        {123456.789f, "- 123456.789"},
        {4294967040.0f, "- 4294967040.000"},
        {1.0e10f, "- ovf"},
        {-1.0e10f, "- -ovf"},
        {INFINITY, "- inf"},
        {-INFINITY, "- -inf"},
        {NAN, "- nan"},
    };
    size_t i;

    ASSERT_EQ(0, monitor_test_load("p2", "-", "1"));
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        ASSERT(monitor_test_run(cases[i].in));
    }
    ASSERT_EQ((int) (sizeof(cases) / sizeof(cases[0])), monitor_test_log_count);
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        ASSERT_STR_EQ(cases[i].line, monitor_test_log[i]);
    }
    PASS();
}

/*
 * With the log task held, the runs drop the lines beyond the queue and never wait: each run takes far less than the
 * stall
 */
TEST monitor_test_full_queue(
    void)
{
    sc_timing_t timing;
    int i;

    ASSERT_EQ(0, monitor_test_load("p3", "q", "1"));
    monitor_test_stall = true;
    for (i = 0; i < 12; i++) {
        *(float *) param_get_value_ptr(param_get("v")) = (float) i;
        sc_trigger(monitor_test_sched);
        rtos_delay(2);
    }
    sc_get_timing(monitor_test_sched, &timing);
    ASSERT_EQ(12, timing.runs);
    ASSERT(timing.exec_max_us < 50000);
    rtos_delay(MONITOR_TEST_STALL_TICKS + MONITOR_TEST_WAIT_TICKS);
    /* The line in the handler, those of the queue, and the report of the others */
    ASSERT_EQ(1 + LOG_QUEUE_LEN + 1, monitor_test_log_count);
    ASSERT_STR_EQ("q 0.000", monitor_test_log[0]);
    ASSERT_STR_EQ("q 8.000", monitor_test_log[LOG_QUEUE_LEN]);
    ASSERT_STR_EQ("... dropped 3 messages", monitor_test_log[LOG_QUEUE_LEN + 1]);
    PASS();
}

TEST monitor_test_every_zero(
    void)
{
    ASSERT_EQ(-1, monitor_test_load("p4", "z", "0"));
    ASSERT_EQ(IDENTITY_LOAD_STOP_CONFIG, identity_get_load_state());
    ASSERT_STR_EQ("Every 0, min 1", identity_get_load_reason());
    PASS();
}

SUITE(monitor_suite)
{
    RUN_TEST(monitor_test_every);
    RUN_TEST(monitor_test_format);
    RUN_TEST(monitor_test_full_queue);
    RUN_TEST(monitor_test_every_zero);
}

GREATEST_MAIN_DEFS();

static void monitor_test_task(
    void *storage)
{
    static log_output_t output;
    if (!test_disk_start()) {
        fprintf(stderr, "[test error]: Cannot set up\n");
        exit(EXIT_FAILURE);
    }
    log_register(&output, monitor_test_log_handler, NULL);
    RUN_SUITE(monitor_suite);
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
    RTOS_TASK_SYSTEM(MAIN, NULL, monitor_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
