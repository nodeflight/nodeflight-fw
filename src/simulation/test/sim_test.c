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
 * Runs a loaded configuration in simulated time, through the interactive mode of simulation/sim.h: the order and the
 * times of the runs against a reference in integer ticks, a schedule of sch_decim, a closed loop against its
 * calculated step response, the zero-order hold of the inputs, and the states of the driver. Taps on the schedules
 * record the runs. The simulated time goes on from test to test; the tests start at multiples of 1 s.
 *
 * The due times over long times, and simultaneous runs of rates without a common divisor, are checked on the functions
 * of simulation/sch_sim.h alone.
 */

#include "simulation/sch_sim.h"
#include "simulation/sim.h"
#include "simulation/sim_in.h"
#include "simulation/sim_out.h"

#include "core/identity.h"
#include "core/link.h"
#include "core/param.h"
#include "core/scheduler.h"
#include "core/test/test_disk.h"
#include "integration/rtos.h"
#include "lib/arming.h"

#include "greatest.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The lines of sch_sim are not in the order of the priorities; rare and same have one priority */
static const char sim_test_cfg[] = "begin sim 0.1\n"
                                   "var kp float 5 0 100\n"
                                   "sch rare 1\n"
                                   "sch same 1\n"
                                   "sch slow 2\n"
                                   "sch odd 3\n"
                                   "sch fast 5\n"
                                   "mod - sch_sim rare 7\n"
                                   "mod - sch_sim same 7\n"
                                   "mod - sch_sim odd 3000\n"
                                   "mod - sch_sim fast 1000\n"
                                   "mod - sch_decim fast slow 10\n"
                                   "mod in sim_in_f fast setpoint\n"
                                   "mod in_rare sim_in_f rare other\n"
                                   "mod err sub_f fast in.out y.out\n"
                                   "mod u mul_f fast err.out @kp\n"
                                   "mod y int_f fast u.out\n"
                                   "mod - sim_out_f fast y y.out\n"
                                   "mod dt time_diff_f odd\n"
                                   "var pre bool false\n"
                                   "var arm bool false\n"
                                   "var good bool true\n"
                                   "sch half 4\n"
                                   "mod - sch_sim half 2\n"
                                   "mod always arming_always half\n"
                                   "mod gate arming_gate fast @pre @arm @good @good\n"
                                   "mod gate_half arming_gate half @pre @arm @good @good\n"
                                   "mod armed_always arming_to_bool fast always.out\n"
                                   "mod armed_gate arming_to_bool fast gate.out\n"
                                   "mod armed_half arming_to_bool fast gate_half.out\n"
                                   "end sim\n";

#define SIM_TEST_KP 5

/* The names of the schedules, by the numbers that the log has */
enum {
    SIM_TEST_FAST,
    SIM_TEST_SLOW,
    SIM_TEST_ODD,
    SIM_TEST_RARE,
    SIM_TEST_SAME,
    SIM_TEST_SCHEDS
};

static const char *const sim_test_names[SIM_TEST_SCHEDS] = {"fast", "slow", "odd", "rare", "same"};

/* The least common multiple of 1000 Hz, 3000 Hz and 7 Hz */
#define SIM_TEST_TICKS_PER_SEC 21000

typedef struct {
    uint8_t sched;
    uint64_t time_us;
    /* The output of the integrator, of dt and of the input on rare, at the end of the run */
    float y;
    float dt;
    float in_rare;
    bool armed_always;
    bool armed_gate;
    bool armed_half;
} sim_test_run_t;

#define SIM_TEST_RUNS_MAX 100000

static sim_test_run_t sim_test_runs[SIM_TEST_RUNS_MAX];
static volatile uint32_t sim_test_run_count;

static sc_tap_t sim_test_taps[SIM_TEST_SCHEDS];

static const float *sim_test_y;
static const float *sim_test_dt;
static const float *sim_test_in_rare;
static const bool *sim_test_armed_always;
static const bool *sim_test_armed_gate;
static const bool *sim_test_armed_half;

/* The time of the last end of a run, and the number of them */
static volatile uint64_t sim_test_reached_us;
static volatile int sim_test_reached_count;

static void sim_test_tap(
    model_time_t start,
    void *storage)
{
    sim_test_run_t *run;

    if (sim_test_run_count < SIM_TEST_RUNS_MAX) {
        run = &sim_test_runs[sim_test_run_count];
        run->sched = (uint8_t) ((sc_tap_t *) storage - sim_test_taps);
        run->time_us = model_time_now().us;
        run->y = *sim_test_y;
        run->dt = *sim_test_dt;
        run->in_rare = *sim_test_in_rare;
        run->armed_always = *sim_test_armed_always;
        run->armed_gate = *sim_test_armed_gate;
        run->armed_half = *sim_test_armed_half;
    }
    sim_test_run_count++;
}

static void sim_test_reached(
    uint64_t time_us,
    void *storage)
{
    sim_test_reached_us = time_us;
    sim_test_reached_count++;
}

/**
 * Waits for the end of a run of the simulation, at most 10 s
 */
static enum greatest_test_res sim_test_wait(
    uint64_t time_us,
    int reached_count)
{
    int i;

    for (i = 0; i < 10000 && sim_test_reached_count == reached_count; i++) {
        rtos_delay(1);
    }
    ASSERT_EQ_FMT(reached_count + 1, sim_test_reached_count, "%d");
    ASSERT_EQ_FMT((unsigned long) time_us, (unsigned long) sim_test_reached_us, "%lu");
    ASSERT_EQ_FMT((unsigned long) time_us, (unsigned long) sim_get_time_us(), "%lu");
    ASSERT(!sim_is_running());
    PASS();
}

/**
 * Runs the simulation to a time, with an empty log
 */
static enum greatest_test_res sim_test_run_until(
    uint64_t time_us)
{
    int count = sim_test_reached_count;

    sim_test_run_count = 0;
    ASSERT_EQ(SIM_STATUS_OK, sim_run_until(time_us, sim_test_reached, NULL));
    CHECK_CALL(sim_test_wait(time_us, count));
    ASSERT_GTE(SIM_TEST_RUNS_MAX, sim_test_run_count);
    PASS();
}

/**
 * Runs the simulation to the next full second
 */
static enum greatest_test_res sim_test_align(
    void)
{
    uint64_t rest = sim_get_time_us() % 1000000;

    if (rest != 0) {
        CHECK_CALL(sim_test_run_until(sim_get_time_us() - rest + 1000000));
    }
    PASS();
}

/**
 * 3 kHz, 1 kHz, 7 Hz and 1 MHz step by step: the times against n / frequency
 *
 * @verifies nffwsim-time-1@1
 */
TEST sim_test_due_times(
    uint32_t frequency)
{
    sch_sim_due_t due = {0};
    uint64_t n;

    for (n = 0; n < 5000000; n++) {
        uint64_t expected = n * 1000000 / frequency;

        if (sch_sim_due_get_us(&due, frequency) != expected) {
            FAILm("Due time differs from n / frequency");
        }
        sch_sim_due_advance(&due, frequency);
    }
    PASS();
}

/**
 * Every third run at 3 kHz meets one at 1 kHz, after a year as at the start; 7 Hz meets both once per second
 *
 * @verifies nffwsim-time-1@1
 */
TEST sim_test_due_meets(
    uint64_t start_sec)
{
    sch_sim_due_t khz3 = {.sec = start_sec};
    sch_sim_due_t khz1 = {.sec = start_sec};
    sch_sim_due_t hz7 = {.sec = start_sec};
    uint32_t meets = 0;
    uint32_t i;

    for (i = 0; i < 3000000; i++) {
        bool before = sch_sim_due_before(&khz3, 3000, &khz1, 1000);
        bool after = sch_sim_due_before(&khz1, 1000, &khz3, 3000);

        /* The run at 1 kHz is the first one at or after the one at 3 kHz */
        ASSERT(!after);
        ASSERT_EQ(i % 3 != 0, before);
        if (!before) {
            sch_sim_due_advance(&khz1, 1000);
        }
        while (sch_sim_due_before(&hz7, 7, &khz3, 3000)) {
            sch_sim_due_advance(&hz7, 7);
        }
        if (!sch_sim_due_before(&khz3, 3000, &hz7, 7)) {
            ASSERT_EQ(0, khz3.part);
            meets++;
        }
        sch_sim_due_advance(&khz3, 3000);
    }
    ASSERT_EQ(1000, meets);
    PASS();
}

/* The first run at or after a time: each microsecond of the first 2 ms, and of the 2 ms before and after 1 s */
TEST sim_test_due_seek(
    uint32_t frequency)
{
    sch_sim_due_t expected = {0};
    sch_sim_due_t due;
    uint64_t time_us;

    for (time_us = 0; time_us < 1002000; time_us++) {
        /* An exact due time is before a time in microseconds if its value rounded down is */
        while (sch_sim_due_get_us(&expected, frequency) < time_us) {
            sch_sim_due_advance(&expected, frequency);
        }
        if (time_us < 2000 || time_us >= 998000) {
            sch_sim_due_seek(&due, frequency, time_us);
            ASSERT_EQ_FMT((unsigned long) expected.sec, (unsigned long) due.sec, "%lu");
            ASSERT_EQ_FMT(expected.part, due.part, "%u");
        }
    }
    PASS();
}

/* The driver starts with the first sch_sim, and waits for the end of the load, which the test sets */
TEST sim_test_waits_for_load(
    void)
{
    int count = sim_test_reached_count;

    ASSERT_EQ(IDENTITY_LOAD_RUNNING, identity_get_load_state());
    ASSERT(sim_exists());
    ASSERT_EQ(SIM_STATUS_OK, sim_run_until(1, sim_test_reached, NULL));
    rtos_delay(20);
    ASSERT_EQ(0, sim_test_run_count);
    ASSERT_EQ(count, sim_test_reached_count);
    ASSERT_EQ(0, model_time_now().us);

    identity_load_complete();
    CHECK_CALL(sim_test_wait(1, count));
    PASS();
}

/**
 * The runs at time 0, from the test before: by priority, then by line; slow waits for the tenth run of fast
 *
 * @verifies nffwsim-time-2@1
 */
TEST sim_test_order(
    void)
{
    static const uint8_t expected[] = {SIM_TEST_FAST, SIM_TEST_ODD, SIM_TEST_RARE, SIM_TEST_SAME};
    uint32_t i;

    ASSERT_EQ_FMT((uint32_t) sizeof(expected), sim_test_run_count, "%u");
    for (i = 0; i < sizeof(expected); i++) {
        ASSERT_STR_EQ(sim_test_names[expected[i]], sim_test_names[sim_test_runs[i].sched]);
        ASSERT_EQ(0, sim_test_runs[i].time_us);
    }
    PASS();
}

/**
 * Compares a run of the log with the expected schedule and time
 */
static enum greatest_test_res sim_test_check_run(
    uint32_t index,
    uint8_t sched,
    uint64_t time_us)
{
    ASSERT_LT(index, sim_test_run_count);
    ASSERT_STR_EQ(sim_test_names[sched], sim_test_names[sim_test_runs[index].sched]);
    ASSERT_EQ_FMT((unsigned long) time_us, (unsigned long) sim_test_runs[index].time_us, "%lu");
    PASS();
}

/**
 * Every run of 10 s, its schedule and time, against a count of ticks of 1/21000 s
 *
 * @verifies nffwsim-time-1@1
 * @verifies nffwsim-time-2@1
 */
TEST sim_test_runs_exact(
    void)
{
    uint32_t index = 0;
    uint32_t tick;

    /* From 1 us on: the runs at 0 are done */
    CHECK_CALL(sim_test_run_until(10000000));
    for (tick = 1; tick < 10 * SIM_TEST_TICKS_PER_SEC; tick++) {
        uint64_t time_us = (uint64_t) tick * 1000000 / SIM_TEST_TICKS_PER_SEC;

        if (tick % 21 == 0) {
            CHECK_CALL(sim_test_check_run(index++, SIM_TEST_FAST, time_us));
            /* The tenth run of fast, run 9, is the first that sch_decim passes on */
            if (tick / 21 % 10 == 9) {
                CHECK_CALL(sim_test_check_run(index++, SIM_TEST_SLOW, time_us));
            }
        }
        if (tick % 7 == 0) {
            CHECK_CALL(sim_test_check_run(index++, SIM_TEST_ODD, time_us));
        }
        if (tick % 3000 == 0) {
            CHECK_CALL(sim_test_check_run(index++, SIM_TEST_RARE, time_us));
            CHECK_CALL(sim_test_check_run(index++, SIM_TEST_SAME, time_us));
        }
    }
    ASSERT_EQ_FMT(index, sim_test_run_count, "%u");
    PASS();
}

/* time_diff_f on 3 kHz gives the simulated 333 and 334 us, not the time of the host */
TEST sim_test_time_diff(
    void)
{
    uint32_t i;
    uint32_t odd = 0;

    CHECK_CALL(sim_test_align());
    CHECK_CALL(sim_test_run_until(sim_get_time_us() + 1000000));
    for (i = 0; i < sim_test_run_count; i++) {
        if (sim_test_runs[i].sched == SIM_TEST_ODD) {
            /* Run k of a second is due at floor(k * 1000 / 3) us; run 0 comes 334 us after the one before */
            uint32_t period_us = (odd % 3 == 0) ? 334 : 333;

            ASSERT_IN_RANGE((double) period_us / (double) 1000000, (double) sim_test_runs[i].dt, 1e-9);
            odd++;
        }
    }
    ASSERT_EQ(3000, odd);
    PASS();
}

/**
 * y[n] = y[n-1] + kp * T * (r - y[n-1]), from y = 0 and a step of r to 1, is 1 - (1 - kp * T)^(n+1): the loop reads the
 * integrator of the run before
 *
 * @verifies nffwplt-sch-1@1
 */
TEST sim_test_step_response(
    void)
{
    /* -fsingle-precision-constant: a literal is a float */
    const double one = 1;
    double expected;
    uint32_t n = 0;
    uint32_t i;

    CHECK_CALL(sim_test_align());
    ASSERT(*sim_test_y == 0.0f);
    ASSERT_EQ(SIM_STATUS_OK, sim_set_input_float(sim_in_get_by_name("setpoint"), 1.0f));
    CHECK_CALL(sim_test_run_until(sim_get_time_us() + 1000000));
    for (i = 0; i < sim_test_run_count; i++) {
        if (sim_test_runs[i].sched == SIM_TEST_FAST) {
            expected = one - pow(one - (double) SIM_TEST_KP / (double) 1000, n + 1);
            ASSERT_IN_RANGE(expected, (double) sim_test_runs[i].y, 1e-5);
            n++;
        }
    }
    ASSERT_EQ(1000, n);
    /* sim_out_f gives the same value */
    ASSERT_EQ(sim_test_y, sim_out_get_value_ptr(sim_out_get_next(NULL)));
    PASS();
}

/**
 * An input reaches the module at the next run of its schedule, at 1/7 s, and holds until the next value
 *
 * @verifies nffwsim-io-1@1
 */
TEST sim_test_input_holds(
    void)
{
    sim_in_t *in = sim_in_get_by_name("other");
    uint64_t start;
    uint32_t i;

    ASSERT(in != NULL);
    CHECK_CALL(sim_test_align());
    start = sim_get_time_us();
    /* Past the run at the start of the second */
    CHECK_CALL(sim_test_run_until(start + 1));
    ASSERT_EQ(SIM_STATUS_OK, sim_set_input_float(in, 3.0f));
    ASSERT(*sim_test_in_rare == 0.0f);

    CHECK_CALL(sim_test_run_until(start + 500000));
    for (i = 0; i < sim_test_run_count; i++) {
        const sim_test_run_t *run = &sim_test_runs[i];
        /* At the instant of the change, the runs before the one of rare still see the old value */
        bool changed = run->time_us > start + 142857 || (run->time_us == start + 142857 && run->sched >= SIM_TEST_RARE);

        ASSERT(run->in_rare == (changed ? 3.0f : 0.0f));
    }
    ASSERT(*sim_test_in_rare == 3.0f);
    PASS();
}

/* A run to the current time ends at once and runs nothing; a run to an earlier one is refused */
TEST sim_test_run_until_range(
    void)
{
    uint64_t now;

    CHECK_CALL(sim_test_align());
    now = sim_get_time_us();
    CHECK_CALL(sim_test_run_until(now));
    ASSERT_EQ(0, sim_test_run_count);
    ASSERT_EQ(SIM_STATUS_RANGE, sim_run_until(now - 1, sim_test_reached, NULL));
    ASSERT(!sim_is_running());
    /* The end is not part of the run: the runs due now are the first of the next one */
    CHECK_CALL(sim_test_run_until(now + 1));
    ASSERT_EQ(4, sim_test_run_count);
    PASS();
}

/* A permit that arming_always issues every 500 ms ends 200 ms after each issue, however fast the simulation computes */
TEST sim_test_permit_ends(
    void)
{
    uint32_t armed = 0;
    uint32_t i;

    CHECK_CALL(sim_test_align());
    CHECK_CALL(sim_test_run_until(sim_get_time_us() + 10000000));
    for (i = 0; i < sim_test_run_count; i++) {
        if (sim_test_runs[i].sched == SIM_TEST_FAST) {
            uint32_t age_ms = (uint32_t) (sim_test_runs[i].time_us / 1000 % 500);

            /* fast runs before half, so it sees the permit from 1 ms on */
            ASSERT_EQ_FMT((int) (age_ms > 0 && age_ms < ARMING_LIFETIME_MS), (int) sim_test_runs[i].armed_always, "%d");
            armed += sim_test_runs[i].armed_always;
        }
    }
    ASSERT_EQ(20 * (ARMING_LIFETIME_MS - 1), armed);
    PASS();
}

/* A permit does not end while the simulation stands still */
TEST sim_test_permit_pause(
    void)
{
    uint64_t start;
    uint32_t i;

    CHECK_CALL(sim_test_align());
    start = sim_get_time_us();
    CHECK_CALL(sim_test_run_until(start + 100000));
    rtos_delay(rtos_ms_to_ticks(ARMING_LIFETIME_MS + 100));
    CHECK_CALL(sim_test_run_until(start + ARMING_LIFETIME_MS * 1000));
    for (i = 0; i < sim_test_run_count; i++) {
        ASSERT(sim_test_runs[i].armed_always);
    }
    ASSERT_GT(sim_test_run_count, 0);
    PASS();
}

/**
 * Sets the inputs of the gates and runs the simulation on
 */
static enum greatest_test_res sim_test_gate_step(
    bool pre_arm,
    bool arm,
    uint32_t time_us)
{
    *(bool *) param_get_value_ptr(param_get("pre")) = pre_arm;
    *(bool *) param_get_value_ptr(param_get("arm")) = arm;
    CHECK_CALL(sim_test_run_until(sim_get_time_us() + time_us));
    PASS();
}

/* A gate that runs every 1 ms stays armed over a pause of the simulation, which is no dropout of its schedule */
TEST sim_test_gate_pause(
    void)
{
    uint32_t i;

    CHECK_CALL(sim_test_gate_step(false, false, 10000));
    CHECK_CALL(sim_test_gate_step(true, false, 10000));
    ASSERT_FALSE(*sim_test_armed_gate);
    CHECK_CALL(sim_test_gate_step(true, true, 10000));
    ASSERT(*sim_test_armed_gate);
    rtos_delay(rtos_ms_to_ticks(ARMING_LIFETIME_MS + 100));
    CHECK_CALL(sim_test_gate_step(true, true, 10000));
    ASSERT_GT(sim_test_run_count, 0);
    for (i = 0; i < sim_test_run_count; i++) {
        ASSERT(sim_test_runs[i].armed_gate);
    }
    PASS();
}

/* A gate that runs every 500 ms never arms: each run is a dropout, also when the simulation computes it in less time */
TEST sim_test_gate_dropout(
    void)
{
    uint32_t i;

    CHECK_CALL(sim_test_gate_step(false, false, 1000000));
    CHECK_CALL(sim_test_gate_step(true, false, 1000000));
    CHECK_CALL(sim_test_gate_step(true, true, 1000000));
    for (i = 0; i < sim_test_run_count; i++) {
        ASSERT_FALSE(sim_test_runs[i].armed_half);
    }
    CHECK_CALL(sim_test_gate_step(false, false, 1000));
    PASS();
}

/* While it runs, the simulation refuses a run and an input; it stops for its starter only, without the end message */
TEST sim_test_busy_and_stop(
    void)
{
    static int owner;
    int count = sim_test_reached_count;
    uint64_t end = sim_get_time_us() + 1000000000000;
    int i;

    sim_test_run_count = 0;
    ASSERT_EQ(SIM_STATUS_OK, sim_run_until(end, sim_test_reached, &owner));
    ASSERT_EQ(SIM_STATUS_BUSY, sim_run_until(end, sim_test_reached, &owner));
    ASSERT_EQ(SIM_STATUS_BUSY, sim_set_input_float(sim_in_get_by_name("setpoint"), 0.0f));
    sim_stop(NULL);
    rtos_delay(5);
    ASSERT(sim_is_running());
    sim_stop(&owner);
    for (i = 0; i < 1000 && sim_is_running(); i++) {
        rtos_delay(1);
    }
    ASSERT(!sim_is_running());
    ASSERT_LT(sim_get_time_us(), end);
    ASSERT_EQ(count, sim_test_reached_count);
    /* Still usable */
    CHECK_CALL(sim_test_run_until(sim_get_time_us() + 1000));
    PASS();
}

typedef struct {
    const char *name;
    const char *lines;
    const char *reason;
} sim_test_line_t;

/* Each load has a schedule of its own, as the schedules stay */
static const sim_test_line_t sim_test_lines[] = {
    {"freq_zero", "sch b1 0\nmod - sch_sim b1 0\n", "Freq 0, 1<=x<=1000000"},
    {"freq_high", "sch b2 0\nmod - sch_sim b2 1000001\n", "Freq 1000001, 1<=x<=1000000"},
    {"source", "sch b3 0\nmod - sch_sim b3 10\nmod - sch_sim b3 10\n", "Sch b3 has source"},
    {"pause_order", "sch b12 0\nmod - sch_sim b12 10\nmod - sch_sim_pause b12 5 5\n", "Pause 5 5, 0<=x<y"},
    {"pause_negative", "sch b13 0\nmod - sch_sim b13 10\nmod - sch_sim_pause b13 -1 5\n", "Pause -1 5, 0<=x<y"},
    {"pause_source", "sch b14 0\nmod - sch_sim_pause b14 0 5\nmod - sch_sim b14 10\n", "No sch_sim b14"},
    {"pause_overlap_before",
     "sch b15 0\nmod - sch_sim b15 10\nmod - sch_sim_pause b15 5 9\nmod - sch_sim_pause b15 1 6\n",
     "Pause 1 6 overlaps"},
    {"pause_overlap_after",
     "sch b16 0\nmod - sch_sim b16 10\nmod - sch_sim_pause b16 5 9\nmod - sch_sim_pause b16 8 12\n",
     "Pause 8 12 overlaps"},
    {"pause_overlap_around",
     "sch b17 0\nmod - sch_sim b17 10\nmod - sch_sim_pause b17 5 9\nmod - sch_sim_pause b17 1 12\n",
     "Pause 1 12 overlaps"},
    {"input", "sch b4 0\nmod a sim_in_f b4 setpoint\n", "Dup input setpoint"},
    {"input_name", "sch b5 0\nmod a sim_in_f b5 \"a b\"\n", "Bad channel name"},
    {"input_empty", "sch b6 0\nmod a sim_in_f b6 \"\"\n", "Bad channel name"},
    {"input_types", "sch b8 0\nmod a sim_in_b b8 setpoint\n", "Dup input setpoint"},
    {"input_bool", "sch b9 0\nmod a sim_in_b b9 sw\nmod b sim_in_f b9 sw\n", "Dup input sw"},
    {"input_bool_name", "sch b10 0\nmod a sim_in_b b10 \"a b\"\n", "Bad channel name"},
    {"record_types", "sch b11 0\nmod a sim_in_b b11 z2\nmod - sim_out_b b11 y a.out\n", "Dup record y"},
    {"record", "sch b7 0\nmod a sim_in_f b7 z\nmod - sim_out_f b7 y a.out\n", "Dup record y"},
};

TEST sim_test_bad_line(
    const sim_test_line_t *line)
{
    char cfg[256];

    snprintf(cfg, sizeof(cfg), "begin bad 0.1\n%send bad\n", line->lines);
    ASSERT_EQ(-1, test_disk_load(cfg, strlen(cfg)));
    ASSERT_STR_EQ(line->reason, identity_get_load_reason());
    PASS();
}

#define SIM_TEST_PRIORITIES 3

static char sim_test_order_runs[64];

static void sim_test_order_tap(
    model_time_t start,
    void *storage)
{
    size_t len = strlen(sim_test_order_runs);

    if (len + 1 < sizeof(sim_test_order_runs)) {
        sim_test_order_runs[len] = *(const char *) storage;
    }
}

/**
 * Three schedules with common due times, their lines in the given order: they run by falling priority
 *
 * @param order the priorities in the order of the lines, as digits
 *
 * @verifies nffwsim-time-2@1
 */
TEST sim_test_line_order(
    const char *order)
{
    static const char digits[] = "123";
    static sc_tap_t taps[SIM_TEST_PRIORITIES];
    char cfg[512];
    char name[16];
    int len = snprintf(cfg, sizeof(cfg), "begin order 0.1\n");
    int i;

    /* Each load has schedules of its own, as the schedules stay */
    for (i = 0; i < SIM_TEST_PRIORITIES; i++) {
        len += snprintf(&cfg[len], sizeof(cfg) - len, "sch o%s_%c %c\n", order, order[i], order[i]);
    }
    for (i = 0; i < SIM_TEST_PRIORITIES; i++) {
        len += snprintf(&cfg[len], sizeof(cfg) - len, "mod - sch_sim o%s_%c 1\n", order, order[i]);
    }
    len += snprintf(&cfg[len], sizeof(cfg) - len, "end order\n");
    ASSERT_EQ(0, test_disk_load(cfg, (size_t) len));
    for (i = 0; i < SIM_TEST_PRIORITIES; i++) {
        snprintf(name, sizeof(name), "o%s_%c", order, digits[i]);
        taps[i].run = sim_test_order_tap;
        taps[i].storage = (void *) &digits[i];
        sc_add_tap(sc_get(name), &taps[i]);
    }

    memset(sim_test_order_runs, 0, sizeof(sim_test_order_runs));
    CHECK_CALL(sim_test_run_until(sim_get_time_us() + 1000000));
    for (i = 0; i < SIM_TEST_PRIORITIES; i++) {
        snprintf(name, sizeof(name), "o%s_%c", order, digits[i]);
        sc_remove_tap(sc_get(name), &taps[i]);
    }
    ASSERT_GTE(strlen(sim_test_order_runs), SIM_TEST_PRIORITIES);
    for (i = 0; sim_test_order_runs[i] != '\0'; i++) {
        ASSERT_EQ_FMT("321"[i % SIM_TEST_PRIORITIES], sim_test_order_runs[i], "%c");
    }
    PASS();
}

SUITE(sim_due)
{
    greatest_set_test_suffix("3000");
    RUN_TEST1(sim_test_due_times, 3000);
    greatest_set_test_suffix("1000");
    RUN_TEST1(sim_test_due_times, 1000);
    greatest_set_test_suffix("7");
    RUN_TEST1(sim_test_due_times, 7);
    greatest_set_test_suffix("1000000");
    RUN_TEST1(sim_test_due_times, 1000000);
    greatest_set_test_suffix("3000");
    RUN_TEST1(sim_test_due_seek, 3000);
    greatest_set_test_suffix("7");
    RUN_TEST1(sim_test_due_seek, 7);
    greatest_set_test_suffix("999999");
    RUN_TEST1(sim_test_due_seek, 999999);
    greatest_set_test_suffix("1000000");
    RUN_TEST1(sim_test_due_seek, 1000000);
    greatest_set_test_suffix("start");
    RUN_TEST1(sim_test_due_meets, 0);
    greatest_set_test_suffix("year");
    RUN_TEST1(sim_test_due_meets, 365 * 24 * 3600);
}

/* In this order: the tests share the simulated time and the state of the modules */
SUITE(sim_run)
{
    RUN_TEST(sim_test_waits_for_load);
    RUN_TEST(sim_test_order);
    RUN_TEST(sim_test_runs_exact);
    RUN_TEST(sim_test_time_diff);
    RUN_TEST(sim_test_step_response);
    RUN_TEST(sim_test_input_holds);
    RUN_TEST(sim_test_run_until_range);
    RUN_TEST(sim_test_permit_ends);
    RUN_TEST(sim_test_permit_pause);
    RUN_TEST(sim_test_gate_pause);
    RUN_TEST(sim_test_gate_dropout);
    RUN_TEST(sim_test_busy_and_stop);
}

/* Last: each load replaces the outputs and parameters of the one before */
SUITE(sim_config)
{
    static const char *const orders[] = {"123", "132", "213", "231", "312", "321"};
    size_t i;

    /* First: the schedules of a load with an error stay without a period, and stop each later load */
    for (i = 0; i < sizeof(orders) / sizeof(orders[0]); i++) {
        greatest_set_test_suffix(orders[i]);
        RUN_TEST1(sim_test_line_order, orders[i]);
    }
    for (i = 0; i < sizeof(sim_test_lines) / sizeof(sim_test_lines[0]); i++) {
        greatest_set_test_suffix(sim_test_lines[i].name);
        RUN_TEST1(sim_test_bad_line, &sim_test_lines[i]);
    }
}

GREATEST_MAIN_DEFS();

static void sim_test_task(
    void *storage)
{
    lk_type_t type;
    uint32_t i;

    if (!test_disk_start() || test_disk_load(sim_test_cfg, strlen(sim_test_cfg)) < 0) {
        fprintf(stderr, "[test error]: Cannot set up\n");
        exit(EXIT_FAILURE);
    }
    /*
     * Sets the load status back to running, for sim_test_waits_for_load. The driver has not seen the end of the load,
     * as this task is above it.
     */
    identity_init();
    sim_test_y = lk_find("y.out", &type);
    sim_test_dt = lk_find("dt.out", &type);
    sim_test_in_rare = lk_find("in_rare.out", &type);
    sim_test_armed_always = lk_find("armed_always.out", &type);
    sim_test_armed_gate = lk_find("armed_gate.out", &type);
    sim_test_armed_half = lk_find("armed_half.out", &type);
    for (i = 0; i < SIM_TEST_SCHEDS; i++) {
        sim_test_taps[i].run = sim_test_tap;
        sim_test_taps[i].storage = &sim_test_taps[i];
        sc_add_tap(sc_get(sim_test_names[i]), &sim_test_taps[i]);
    }

    RUN_SUITE(sim_due);
    RUN_SUITE(sim_run);
    RUN_SUITE(sim_config);
    GREATEST_PRINT_REPORT();
    exit(greatest_all_passed() ? EXIT_SUCCESS : EXIT_FAILURE);
}

int main(
    int argc,
    char **argv)
{
    static RTOS_TASK_STACK_MODULE(NFCP) stack;

    GREATEST_MAIN_BEGIN();

    rtos_init();
    sc_init();
    if (RTOS_TASK_MODULE(NFCP, "test", NULL, &stack, sim_test_task, NULL) < 0) {
        return EXIT_FAILURE;
    }
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
