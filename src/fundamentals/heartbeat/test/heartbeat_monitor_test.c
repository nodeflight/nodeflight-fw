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
 * Checks heartbeat_source, heartbeat_source_gated and heartbeat_monitor through a configuration, in simulated model
 * time: the test sets the time and triggers each run. The test task is below the schedules, so a trigger returns after
 * the run.
 *
 * @program-verifies nffwfun-beat-1@1
 * @program-verifies nffwfun-beat-2@1
 */

#include "core/fault_monitor.h"
#include "core/identity.h"
#include "core/link.h"
#include "core/log.h"
#include "core/module.h"
#include "core/param.h"
#include "core/scheduler.h"
#include "core/test/test_disk.h"
#include "core/test/test_fault.h"
#include "integration/rtos.h"
#include "lib/heartbeat.h"
#include "model_time_sim.h"
#include "fundamentals/heartbeat/heartbeat_monitor_md.h"

#include "greatest.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HEARTBEAT_MONITOR_TEST_MAX_AGE_MS 10

/*
 * The sources are in one stage and their monitors in the next one, in each direction, as either schedule can have the
 * higher priority. The schedules of the monitors run once after each run of low and of high. sch_manual gives low
 * and high a period and never triggers them.
 */
static const char heartbeat_monitor_test_cfg[] = "begin m 0.1\n"
                                                 "var ok bool true\n"
                                                 "sch low 1\n"
                                                 "sch high 4\n"
                                                 "mod - sch_manual low 1\n"
                                                 "mod - sch_manual high 1\n"
                                                 "mod low_beat heartbeat_source low\n"
                                                 "mod high_beat heartbeat_source high\n"
                                                 "mod gated heartbeat_source_gated high @ok\n"
                                                 "end m\n"
                                                 "begin n 0.1\n"
                                                 "sch at_low 1\n"
                                                 "sch at_high 4\n"
                                                 "mod - sch_decim low at_low 1\n"
                                                 "mod - sch_decim high at_high 1\n"
                                                 "mod from_low heartbeat_monitor at_low high_beat.out 0.01\n"
                                                 "mod from_high heartbeat_monitor at_high low_beat.out 0.01\n"
                                                 "mod from_gated heartbeat_monitor at_low gated.out 0.01\n"
                                                 "end n\n";

static const bool *heartbeat_monitor_test_from_low;
static const bool *heartbeat_monitor_test_from_high;
static const bool *heartbeat_monitor_test_from_gated;
static heartbeat_t *heartbeat_monitor_test_high_beat;
static bool *heartbeat_monitor_test_ok;

static const void *heartbeat_monitor_test_link(
    const char *name,
    lk_type_t expected)
{
    lk_type_t type = LK_TYPE_NULL;
    const void *value = lk_find(name, &type);

    if (value == NULL || type != expected) {
        fprintf(stderr, "[test error]: Missing link %s\n", name);
        exit(EXIT_FAILURE);
    }
    return value;
}

static void heartbeat_monitor_test_go_on(
    uint64_t us)
{
    model_time_set((model_time_t) {.us = model_time_now().us + us});
}

/**
 * Runs the monitoring schedule and returns the output
 */
static bool heartbeat_monitor_test_check(
    const char *schedule,
    const bool *healthy)
{
    sc_trigger(sc_get(schedule));
    return *healthy;
}

/* Never issued, from time 0 on, where a run at 0 and none could be mixed up */
TEST heartbeat_monitor_test_first_run(
    void)
{
    ASSERT_EQ(0, model_time_now().us);
    ASSERT_FALSE(*heartbeat_monitor_test_from_low);
    ASSERT_FALSE(heartbeat_monitor_test_check("low", heartbeat_monitor_test_from_low));
    heartbeat_monitor_test_go_on(1000);
    ASSERT_FALSE(heartbeat_monitor_test_check("low", heartbeat_monitor_test_from_low));

    sc_trigger(sc_get("high"));
    /* Written by the monitoring schedule only */
    ASSERT_FALSE(*heartbeat_monitor_test_from_low);
    ASSERT(heartbeat_monitor_test_check("low", heartbeat_monitor_test_from_low));
    PASS();
}

static enum greatest_test_res heartbeat_monitor_test_age(
    const char *monitoring,
    const char *monitored,
    const bool *healthy)
{
    int i;

    for (i = 0; i < 3; i++) {
        sc_trigger(sc_get(monitored));
        ASSERT(heartbeat_monitor_test_check(monitoring, healthy));
        heartbeat_monitor_test_go_on((HEARTBEAT_MONITOR_TEST_MAX_AGE_MS - 1) * 1000);
        ASSERT(heartbeat_monitor_test_check(monitoring, healthy));
        heartbeat_monitor_test_go_on(1000);
        /* Keeps its value until the monitoring schedule runs, also if that never happens */
        ASSERT(*healthy);
        ASSERT_FALSE(heartbeat_monitor_test_check(monitoring, healthy));
    }
    PASS();
}

TEST heartbeat_monitor_test_max_age(
    void)
{
    CHECK_CALL(heartbeat_monitor_test_age("low", "high", heartbeat_monitor_test_from_low));
    CHECK_CALL(heartbeat_monitor_test_age("high", "low", heartbeat_monitor_test_from_high));
    PASS();
}

/* Revoked by the run in which healthy is false, not only by its age */
TEST heartbeat_monitor_test_gated(
    void)
{
    sc_trigger(sc_get("high"));
    ASSERT(heartbeat_monitor_test_check("low", heartbeat_monitor_test_from_gated));
    *heartbeat_monitor_test_ok = false;
    ASSERT(heartbeat_monitor_test_check("low", heartbeat_monitor_test_from_gated));
    sc_trigger(sc_get("high"));
    ASSERT_FALSE(heartbeat_monitor_test_check("low", heartbeat_monitor_test_from_gated));
    /* The schedule itself runs */
    ASSERT(*heartbeat_monitor_test_from_low);

    *heartbeat_monitor_test_ok = true;
    ASSERT_FALSE(heartbeat_monitor_test_check("low", heartbeat_monitor_test_from_gated));
    sc_trigger(sc_get("high"));
    ASSERT(heartbeat_monitor_test_check("low", heartbeat_monitor_test_from_gated));
    /* As the other source, too old without a run */
    heartbeat_monitor_test_go_on(HEARTBEAT_MONITOR_TEST_MAX_AGE_MS * 1000);
    ASSERT_FALSE(heartbeat_monitor_test_check("low", heartbeat_monitor_test_from_gated));
    PASS();
}

TEST heartbeat_monitor_test_damaged(
    void)
{
    int i;

    for (i = 0; i < 2; i++) {
        rtos_atomic_u32_t *word = &heartbeat_monitor_test_high_beat->words[i];

        sc_trigger(sc_get("high"));
        ASSERT(heartbeat_monitor_test_check("low", heartbeat_monitor_test_from_low));
        rtos_atomic_u32_store(word, rtos_atomic_u32_load(word) ^ 0x100);
        ASSERT_FALSE(heartbeat_monitor_test_check("low", heartbeat_monitor_test_from_low));
    }
    sc_trigger(sc_get("high"));
    ASSERT(heartbeat_monitor_test_check("low", heartbeat_monitor_test_from_low));
    PASS();
}

/* The monitoring schedule runs between the two words of the source: the heartbeat is as old as the first word */
TEST heartbeat_monitor_test_interrupted(
    void)
{
    heartbeat_t next;

    sc_trigger(sc_get("high"));
    heartbeat_monitor_test_go_on((HEARTBEAT_MONITOR_TEST_MAX_AGE_MS - 1) * 1000);
    heartbeat_issue(&next);
    rtos_atomic_u32_store(&heartbeat_monitor_test_high_beat->words[0], rtos_atomic_u32_load(&next.words[0]));
    ASSERT(heartbeat_monitor_test_check("low", heartbeat_monitor_test_from_low));
    heartbeat_monitor_test_go_on(1000);
    ASSERT(heartbeat_monitor_test_check("low", heartbeat_monitor_test_from_low));
    rtos_atomic_u32_store(&heartbeat_monitor_test_high_beat->words[1], rtos_atomic_u32_load(&next.words[1]));
    ASSERT(heartbeat_monitor_test_check("low", heartbeat_monitor_test_from_low));
    PASS();
}

/* What the monitors could change beside their outputs */
typedef struct {
    uint32_t inputs[3][2];
    uint32_t faults;
    int log_lines;
    uint32_t runs[3];
    bool ok;
    bool other;
} heartbeat_monitor_test_state_t;

static int heartbeat_monitor_test_log_lines;

static void heartbeat_monitor_test_log_handler(
    rtos_task_t *task,
    rtos_tick_t tick,
    const char *message,
    void *storage)
{
    heartbeat_monitor_test_log_lines++;
}

static heartbeat_monitor_test_state_t heartbeat_monitor_test_state(
    void)
{
    static const char *const inputs[] = {"low_beat.out", "high_beat.out", "gated.out"};
    static const char *const schedules[] = {"low", "high", "at_high"};
    heartbeat_monitor_test_state_t state;
    sc_timing_t timing;
    int i;

    /* Also the padding, for the comparison of the memory */
    memset(&state, 0, sizeof(state));
    for (i = 0; i < 3; i++) {
        const heartbeat_t *input = heartbeat_monitor_test_link(inputs[i], LK_TYPE_HEARTBEAT);

        state.inputs[i][0] = rtos_atomic_u32_load(&input->words[0]);
        state.inputs[i][1] = rtos_atomic_u32_load(&input->words[1]);
        sc_get_timing(sc_get(schedules[i]), &timing);
        state.runs[i] = timing.runs;
    }
    state.faults = fault_monitor_test_total();
    state.log_lines = heartbeat_monitor_test_log_lines;
    state.ok = *heartbeat_monitor_test_ok;
    state.other = *heartbeat_monitor_test_from_high;
    return state;
}

/**
 * Runs the schedule of two monitors alone, with a heartbeat that is young, too old and damaged: only their outputs change
 *
 * @verifies nffwfun-beat-4@1
 */
TEST heartbeat_monitor_test_only_reports(
    void)
{
    static log_output_t output;
    heartbeat_monitor_test_state_t before;
    heartbeat_monitor_test_state_t after;
    fault_monitor_t *fault = fault_monitor_register("test", "fault");
    int i;

    /* The log task is above this one, so a line is there after the call */
    log_register(&output, heartbeat_monitor_test_log_handler, NULL);
    before = heartbeat_monitor_test_state();
    log_println("line");
    ASSERT(fault != NULL);
    fault_monitor_report(fault);
    after = heartbeat_monitor_test_state();
    /* The comparison sees both */
    ASSERT_EQ(before.log_lines + 1, after.log_lines);
    ASSERT_EQ(before.faults + 1, after.faults);

    sc_trigger(sc_get("high"));
    for (i = 0; i < 3; i++) {
        if (i == 1) {
            heartbeat_monitor_test_go_on(HEARTBEAT_MONITOR_TEST_MAX_AGE_MS * 1000);
        } else if (i == 2) {
            sc_trigger(sc_get("high"));
            rtos_atomic_u32_store(&heartbeat_monitor_test_high_beat->words[1], 1);
        }
        before = heartbeat_monitor_test_state();
        ASSERT_EQ(i == 0, heartbeat_monitor_test_check("at_low", heartbeat_monitor_test_from_low));
        after = heartbeat_monitor_test_state();
        ASSERT_MEM_EQ(&before, &after, sizeof(before));
    }
    PASS();
}

/**
 * Runs on across 2^32 ms; then a stop: too old also when these milliseconds repeat, until the next issue
 *
 * @verifies nffwfun-beat-3@1
 */
TEST heartbeat_monitor_test_wrap(
    void)
{
    static const uint64_t later_ms[] = {
        UINT64_C(1) << 22, /* 2^32 us */
        UINT64_C(1) << 31,
        (UINT64_C(1) << 32) - HEARTBEAT_AGE_MAX_MS,
        (UINT64_C(1) << 32) - 1,
    };
    uint64_t stopped_us;
    size_t i;

    for (model_time_set((model_time_t) {.us = ((UINT64_C(1) << 32) - 50) * 1000});
         model_time_now().us < ((UINT64_C(1) << 32) + 50) * 1000;
         heartbeat_monitor_test_go_on(5000)) {
        sc_trigger(sc_get("high"));
        ASSERT(heartbeat_monitor_test_check("low", heartbeat_monitor_test_from_low));
        heartbeat_monitor_test_go_on(4000);
        ASSERT(heartbeat_monitor_test_check("low", heartbeat_monitor_test_from_low));
    }

    sc_trigger(sc_get("high"));
    stopped_us = model_time_now().us;
    for (i = 0; i < sizeof(later_ms) / sizeof(later_ms[0]); i++) {
        model_time_set((model_time_t) {.us = stopped_us + later_ms[i] * 1000});
        ASSERT_FALSE(heartbeat_monitor_test_check("low", heartbeat_monitor_test_from_low));
    }
    for (i = 0; i <= HEARTBEAT_MONITOR_TEST_MAX_AGE_MS; i++) {
        heartbeat_monitor_test_go_on(1000);
        ASSERT_FALSE(heartbeat_monitor_test_check("low", heartbeat_monitor_test_from_low));
    }
    sc_trigger(sc_get("high"));
    ASSERT(heartbeat_monitor_test_check("low", heartbeat_monitor_test_from_low));
    PASS();
}

/* The names of the schedules are new in each load, as the schedules stay */
static enum greatest_test_res heartbeat_monitor_test_load(
    const char *stage,
    const char *line,
    const char *reason)
{
    char cfg[256];

    snprintf(
        cfg,
        sizeof(cfg),
        "begin %s 0.1\nsch %s 0\nmod - sch_manual %s 1\n"
        "mod beat heartbeat_source %s\nmod permit arming_always %s\nmod x %s\nend %s\n",
        stage,
        stage,
        stage,
        stage,
        stage,
        line,
        stage);
    if (reason == NULL) {
        ASSERT_EQ(0, test_disk_load(cfg, strlen(cfg)));
    } else {
        ASSERT_EQ(-1, test_disk_load(cfg, strlen(cfg)));
        ASSERT_STR_EQ(reason, identity_get_load_reason());
    }
    PASS();
}

TEST heartbeat_monitor_test_limits(
    void)
{
    static const float bad[] = {NAN, INFINITY, -INFINITY, -0.0f, 60.00001f};
    static const char *const reason = "Bad max_age, 0.001<=x<=60";
    static uint32_t storage[32];
    size_t i;

    CHECK_CALL(heartbeat_monitor_test_load("r0", "heartbeat_monitor r0 beat.out 0", reason));
    CHECK_CALL(heartbeat_monitor_test_load("r1", "heartbeat_monitor r1 beat.out -0.01", reason));
    CHECK_CALL(heartbeat_monitor_test_load("r2", "heartbeat_monitor r2 beat.out 0.0004", reason));
    CHECK_CALL(heartbeat_monitor_test_load("r3", "heartbeat_monitor r3 beat.out 60.1", reason));
    CHECK_CALL(heartbeat_monitor_test_load("r4", "heartbeat_monitor r4 beat.out 0.001", NULL));
    CHECK_CALL(heartbeat_monitor_test_load("r5", "heartbeat_monitor r5 beat.out 60", NULL));

    /* The configuration has no word for a NaN, so the init gets it from here */
    ASSERT(heartbeat_monitor_storage_size <= sizeof(storage));
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        md_arg_t args[] = {
            [HEARTBEAT_MONITOR_ARG_SCHEDULE] = {.sched = sc_get("low")},
            [HEARTBEAT_MONITOR_ARG_IN] = {.name = "beat.out"},
            [HEARTBEAT_MONITOR_ARG_MAX_AGE] = {.const_float = bad[i]},
        };
        ASSERT_EQ(-1, heartbeat_monitor_init(NULL, NULL, args, storage));
    }
    PASS();
}

/* A permit is no heartbeat, and a heartbeat arms nothing */
TEST heartbeat_monitor_test_types(
    void)
{
    CHECK_CALL(heartbeat_monitor_test_load("t0", "heartbeat_monitor t0 permit.out 0.01", "Bad type permit.out"));
    CHECK_CALL(heartbeat_monitor_test_load("t1", "arming_to_bool t1 beat.out", "Bad type beat.out"));
    PASS();
}

SUITE(heartbeat_monitor_test)
{
    RUN_TEST(heartbeat_monitor_test_first_run);
    RUN_TEST(heartbeat_monitor_test_max_age);
    RUN_TEST(heartbeat_monitor_test_gated);
    RUN_TEST(heartbeat_monitor_test_damaged);
    RUN_TEST(heartbeat_monitor_test_interrupted);
    RUN_TEST(heartbeat_monitor_test_only_reports);
    RUN_TEST(heartbeat_monitor_test_wrap);
    /* Last: each load replaces the links of the one before */
    RUN_TEST(heartbeat_monitor_test_limits);
    RUN_TEST(heartbeat_monitor_test_types);
}

GREATEST_MAIN_DEFS();

static void heartbeat_monitor_test_task(
    void *storage)
{
    model_time_simulate();
    if (!test_disk_start() || test_disk_load(heartbeat_monitor_test_cfg, sizeof(heartbeat_monitor_test_cfg) - 1) != 0) {
        fprintf(stderr, "[test error]: Cannot set up: %s\n", identity_get_load_reason());
        exit(EXIT_FAILURE);
    }
    heartbeat_monitor_test_from_low = heartbeat_monitor_test_link("from_low.healthy", LK_TYPE_BOOL);
    heartbeat_monitor_test_from_high = heartbeat_monitor_test_link("from_high.healthy", LK_TYPE_BOOL);
    heartbeat_monitor_test_from_gated = heartbeat_monitor_test_link("from_gated.healthy", LK_TYPE_BOOL);
    /* A test writes the heartbeat in place of its source */
    heartbeat_monitor_test_high_beat = (heartbeat_t *) heartbeat_monitor_test_link("high_beat.out", LK_TYPE_HEARTBEAT);
    heartbeat_monitor_test_ok = param_get_value_ptr(param_get("ok"));
    RUN_SUITE(heartbeat_monitor_test);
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
    RTOS_TASK_SYSTEM(MAIN, NULL, heartbeat_monitor_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
