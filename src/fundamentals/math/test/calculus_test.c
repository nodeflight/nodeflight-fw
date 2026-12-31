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
 * Checks int_f, int_wrap_f, int_limit_f and der_f through a configuration: the input is a parameter written between the runs of a
 * schedule, the output is read from the link. The schedule has a nominal period of 1 ms, so an input of 1000 is a step
 * of 1 for the integrators. The tests run in a task of the RTOS, as the schedule runs in tasks.
 */

#include "core/scheduler.h"
#include "core/module.h"
#include "core/identity.h"
#include "core/link.h"
#include "core/param.h"
#include "core/test/test_disk.h"

#include "integration/rtos.h"

#include "greatest.h"

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CALCULUS_TEST_WAIT_TICKS 20
#define CALCULUS_TEST_TOL        1e-4f

static const float *calculus_test_out;
static sc_t *calculus_test_sched;
static uint32_t calculus_test_runs;

/**
 * Loads a stage with the schedule `<stage>_s`, the parameter `v` as input, the parameters `reset`, `start`, `min` and
 * `max` for int_limit_f, and the line
 * `mod w <module> <stage>_s @v <args>`; returns the result of the load
 *
 * The schedule is its own source with a decimation factor the test never reaches: only the test triggers it.
 */
static int calculus_test_load_module(
    const char *stage,
    const char *module,
    const char *args)
{
    char cfg[512];
    char name[32];
    const float *out = NULL;
    char reason[IDENTITY_REASON_SIZE];

    snprintf(
        cfg,
        sizeof(cfg),
        "begin %s 0.1\n"
        "sch %s_s 0\n"
        "mod - sch_manual %s_s 1000\n"
        "var v float 0\n"
        "var reset bool false\n"
        "var start float 0\n"
        "var min float 0\n"
        "var max float 0\n"
        "mod w %s %s_s @v %s\n"
        "end %s\n",
        stage,
        stage,
        stage,
        module,
        stage,
        args,
        stage);
    if (test_disk_load(cfg, strlen(cfg)) < 0) {
        return -1;
    }
    if (lk_request("w.out", LK_TYPE_FLOAT, (const void **) &out) < 0 || lk_connect(reason) < 0) {
        return -1;
    }
    snprintf(name, sizeof(name), "%s_s", stage);
    calculus_test_sched = sc_get(name);
    calculus_test_out = out;
    calculus_test_runs = 0;
    return calculus_test_sched != NULL ? 0 : -1;
}

static int calculus_test_load(
    const char *stage,
    const char *args)
{
    return calculus_test_load_module(stage, "int_wrap_f", args);
}

/**
 * Returns whether all runs so far happened. It tells a NaN of the module from that of calculus_test_run().
 */
static bool calculus_test_ran(
    void)
{
    sc_timing_t timing;

    sc_get_timing(calculus_test_sched, &timing);
    return timing.runs == calculus_test_runs;
}

/**
 * Sets the input, through the pointer so that a NaN and an infinity pass, runs the schedule once and waits for the
 * run; returns the output, or a NaN if the run did not happen
 */
static float calculus_test_run(
    float in)
{
    *(float *) param_get_value_ptr(param_get("v")) = in;
    sc_trigger(calculus_test_sched);
    rtos_delay(CALCULUS_TEST_WAIT_TICKS);
    calculus_test_runs++;
    if (!calculus_test_ran()) {
        return NAN;
    }
    return *calculus_test_out;
}

/**
 * Sets the other inputs of int_limit_f, through the pointers so that a NaN and an infinity pass
 */
static void calculus_test_limit(
    bool reset,
    float start,
    float min,
    float max)
{
    *(bool *) param_get_value_ptr(param_get("reset")) = reset;
    *(float *) param_get_value_ptr(param_get("start")) = start;
    *(float *) param_get_value_ptr(param_get("min")) = min;
    *(float *) param_get_value_ptr(param_get("max")) = max;
}

/* The sum of in * period, from 0 */
TEST calculus_test_sum(
    void)
{
    ASSERT_EQ(0, calculus_test_load("cs", "-10 10"));
    ASSERT_EQ(0.0f, *calculus_test_out);
    ASSERT_IN_RANGE(1.0f, calculus_test_run(1000.0f), CALCULUS_TEST_TOL);
    ASSERT_IN_RANGE(2.0f, calculus_test_run(1000.0f), CALCULUS_TEST_TOL);
    ASSERT_IN_RANGE(1.5f, calculus_test_run(-500.0f), CALCULUS_TEST_TOL);
    PASS();
}

/**
 * 0 when the interval holds it, min otherwise; max is exclusive
 *
 * @verifies nffwfun-calc-7@1
 */
TEST calculus_test_start(
    void)
{
    ASSERT_EQ(0, calculus_test_load("c1", "2 5"));
    ASSERT_EQ(2.0f, *calculus_test_out);
    ASSERT_EQ(0, calculus_test_load("c2", "-5 -2"));
    ASSERT_EQ(-5.0f, *calculus_test_out);
    ASSERT_EQ(0, calculus_test_load("c3", "-1 0"));
    ASSERT_EQ(-1.0f, *calculus_test_out);
    ASSERT_EQ(0, calculus_test_load("c4", "0 1"));
    ASSERT_EQ(0.0f, *calculus_test_out);
    PASS();
}

TEST calculus_test_wrap_up(
    void)
{
    ASSERT_EQ(0, calculus_test_load("cu", "0 4"));
    ASSERT_IN_RANGE(1.5f, calculus_test_run(1500.0f), CALCULUS_TEST_TOL);
    ASSERT_IN_RANGE(3.0f, calculus_test_run(1500.0f), CALCULUS_TEST_TOL);
    ASSERT_IN_RANGE(0.5f, calculus_test_run(1500.0f), CALCULUS_TEST_TOL);
    ASSERT_IN_RANGE(2.0f, calculus_test_run(1500.0f), CALCULUS_TEST_TOL);
    PASS();
}

/* The lower bound is inclusive, the upper bound is not: a sum on max restarts at min */
TEST calculus_test_bounds(
    void)
{
    ASSERT_EQ(0, calculus_test_load("cb", "-2 2"));
    ASSERT_IN_RANGE(1.0f, calculus_test_run(1000.0f), CALCULUS_TEST_TOL);
    ASSERT_IN_RANGE(-2.0f, calculus_test_run(1000.0f), CALCULUS_TEST_TOL);
    ASSERT_EQ(-2.0f, calculus_test_run(0.0f));
    ASSERT_IN_RANGE(-1.0f, calculus_test_run(1000.0f), CALCULUS_TEST_TOL);
    ASSERT_IN_RANGE(-2.0f, calculus_test_run(-1000.0f), CALCULUS_TEST_TOL);
    ASSERT_IN_RANGE(-1.0f, calculus_test_run(-3000.0f), CALCULUS_TEST_TOL);
    PASS();
}

TEST calculus_test_wrap_down(
    void)
{
    ASSERT_EQ(0, calculus_test_load("cd", "-2 2"));
    ASSERT_IN_RANGE(-1.0f, calculus_test_run(-1000.0f), CALCULUS_TEST_TOL);
    ASSERT_IN_RANGE(-2.0f, calculus_test_run(-1000.0f), CALCULUS_TEST_TOL);
    ASSERT_IN_RANGE(1.0f, calculus_test_run(-1000.0f), CALCULUS_TEST_TOL);
    ASSERT_IN_RANGE(0.0f, calculus_test_run(-1000.0f), CALCULUS_TEST_TOL);
    PASS();
}

/* A step of more than one interval wraps more than once, in both directions */
TEST calculus_test_big_step(
    void)
{
    ASSERT_EQ(0, calculus_test_load("cg", "0 4"));
    ASSERT_IN_RANGE(2.5f, calculus_test_run(10500.0f), CALCULUS_TEST_TOL);
    ASSERT_IN_RANGE(1.5f, calculus_test_run(-9000.0f), CALCULUS_TEST_TOL);
    ASSERT_IN_RANGE(3.5f, calculus_test_run(-34000.0f), CALCULUS_TEST_TOL);
    PASS();
}

/* The sum holds on a step of more than 2^24 intervals, here 5.03e7, and continues from the held value */
TEST calculus_test_step_limit(
    void)
{
    static const float too_large[] = {5.1e10f, -5.1e10f, 1e20f, -1e20f, 1e37f, -1e37f};
    float held;
    float y;
    size_t i;

    ASSERT_EQ(0, calculus_test_load("cx", "0 3"));
    held = calculus_test_run(1250.0f);
    ASSERT_IN_RANGE(1.25f, held, CALCULUS_TEST_TOL);
    for (i = 0; i < sizeof(too_large) / sizeof(too_large[0]); i++) {
        ASSERT_EQ(held, calculus_test_run(too_large[i]));
    }
    ASSERT_IN_RANGE(2.25f, calculus_test_run(1000.0f), CALCULUS_TEST_TOL);

    /* A step below the limit wraps. Its sum is a whole number, so it differs from the one before */
    y = calculus_test_run(5.0e10f);
    ASSERT(y >= 0.0f && y < 3.0f);
    ASSERT_EQ(roundf(y), y);
    PASS();
}

/**
 * The sum holds on a NaN or an infinity, and continues from the held value
 *
 * @verifies nffwfun-calc-6@1
 */
TEST calculus_test_hold(
    void)
{
    ASSERT_EQ(0, calculus_test_load("ch", "-4 4"));
    ASSERT_IN_RANGE(2.0f, calculus_test_run(2000.0f), CALCULUS_TEST_TOL);
    ASSERT_EQ(*calculus_test_out, calculus_test_run(NAN));
    ASSERT_IN_RANGE(2.0f, *calculus_test_out, CALCULUS_TEST_TOL);
    ASSERT_IN_RANGE(2.0f, calculus_test_run(INFINITY), CALCULUS_TEST_TOL);
    ASSERT_IN_RANGE(2.0f, calculus_test_run(-INFINITY), CALCULUS_TEST_TOL);
    ASSERT_IN_RANGE(3.0f, calculus_test_run(1000.0f), CALCULUS_TEST_TOL);
    PASS();
}

/* Steps of 100 over an interval of 2 pi keep the sum in [min, max) */
TEST calculus_test_many_steps(
    void)
{
    int i;
    float y = 0.0f;

    ASSERT_EQ(0, calculus_test_load("cm", "-3.1415927 3.1415927"));
    for (i = 0; i < 100; i++) {
        y = calculus_test_run(100000.0f);
        ASSERT(y >= -3.1415927f && y < 3.1415927f);
    }
    PASS();
}

TEST calculus_test_bad_range(
    void)
{
    ASSERT_EQ(-1, calculus_test_load("e1", "3 3"));
    ASSERT_EQ(IDENTITY_LOAD_STOP_CONFIG, identity_get_load_state());
    ASSERT_STR_EQ("Bad wrap range", identity_get_load_reason());
    ASSERT_EQ(-1, calculus_test_load("e2", "5 2"));
    ASSERT_STR_EQ("Bad wrap range", identity_get_load_reason());
    /* The interval of 6e38 overflows the single precision, though both bounds are finite */
    ASSERT_EQ(
        -1,
        calculus_test_load("e3", "-300000000000000000000000000000000000000 300000000000000000000000000000000000000"));
    ASSERT_STR_EQ("Bad wrap range", identity_get_load_reason());
    PASS();
}

/* The sum stops at a limit and leaves it in the first run with the other direction, however long it was there */
TEST calculus_test_limit_windup(
    void)
{
    int i;

    ASSERT_EQ(0, calculus_test_load_module("lw", "int_limit_f", "@reset @start @min @max"));
    ASSERT_EQ(0.0f, *calculus_test_out);
    calculus_test_limit(false, 7.0f, -2.0f, 3.0f);
    ASSERT_IN_RANGE(1.0f, calculus_test_run(1000.0f), CALCULUS_TEST_TOL);
    ASSERT_IN_RANGE(2.5f, calculus_test_run(1500.0f), CALCULUS_TEST_TOL);
    for (i = 0; i < 5; i++) {
        ASSERT_EQ(3.0f, calculus_test_run(1000.0f));
    }
    ASSERT_IN_RANGE(2.5f, calculus_test_run(-500.0f), CALCULUS_TEST_TOL);
    for (i = 0; i < 5; i++) {
        ASSERT_EQ(-2.0f, calculus_test_run(-9000.0f));
    }
    ASSERT_IN_RANGE(-1.0f, calculus_test_run(1000.0f), CALCULUS_TEST_TOL);
    PASS();
}

/* The limits apply in a run without a step as well; crossed limits give max, also by one step of float */
TEST calculus_test_limit_moves(
    void)
{
    ASSERT_EQ(0, calculus_test_load_module("lm", "int_limit_f", "@reset @start @min @max"));
    calculus_test_limit(false, 0.0f, 2.0f, 5.0f);
    ASSERT_EQ(0.0f, *calculus_test_out);
    ASSERT_EQ(2.0f, calculus_test_run(0.0f));
    calculus_test_limit(false, 0.0f, -1.0f, 1.0f);
    ASSERT_EQ(1.0f, calculus_test_run(0.0f));
    calculus_test_limit(false, 0.0f, -1.0f, 5.0f);
    ASSERT_EQ(1.0f, calculus_test_run(0.0f));
    calculus_test_limit(false, 0.0f, nextafterf(0.4f, 1.0f), 0.4f);
    ASSERT_EQ(0.4f, calculus_test_run(0.0f));
    calculus_test_limit(false, 0.0f, 3.0f, -3.0f);
    ASSERT_EQ(-3.0f, calculus_test_run(1000.0f));
    calculus_test_limit(false, 0.0f, -4.0f, 4.0f);
    ASSERT_IN_RANGE(-2.0f, calculus_test_run(1000.0f), CALCULUS_TEST_TOL);
    PASS();
}

/* The reset acts by level, takes start within the limits, and does not read in */
TEST calculus_test_limit_reset(
    void)
{
    ASSERT_EQ(0, calculus_test_load_module("lr", "int_limit_f", "@reset @start @min @max"));
    calculus_test_limit(true, 1.5f, -2.0f, 3.0f);
    ASSERT_EQ(1.5f, calculus_test_run(1000.0f));
    ASSERT_EQ(1.5f, calculus_test_run(1000.0f));
    ASSERT_EQ(1.5f, calculus_test_run(NAN));
    calculus_test_limit(true, -0.5f, -2.0f, 3.0f);
    ASSERT_EQ(-0.5f, calculus_test_run(INFINITY));
    calculus_test_limit(false, 9.0f, -2.0f, 3.0f);
    ASSERT_IN_RANGE(0.5f, calculus_test_run(1000.0f), CALCULUS_TEST_TOL);
    calculus_test_limit(true, 9.0f, -2.0f, 3.0f);
    ASSERT_EQ(3.0f, calculus_test_run(0.0f));
    PASS();
}

/* start left out */
TEST calculus_test_limit_no_start(
    void)
{
    ASSERT_EQ(0, calculus_test_load_module("ln", "int_limit_f", "@reset - @min @max"));
    calculus_test_limit(false, 0.0f, -2.0f, 3.0f);
    ASSERT_IN_RANGE(1.0f, calculus_test_run(1000.0f), CALCULUS_TEST_TOL);
    calculus_test_limit(true, 9.0f, -2.0f, 3.0f);
    ASSERT_EQ(0.0f, calculus_test_run(1000.0f));
    calculus_test_limit(true, 9.0f, 1.0f, 3.0f);
    ASSERT_EQ(1.0f, calculus_test_run(0.0f));
    PASS();
}

/**
 * A NaN or an infinity at in adds nothing; at a limit or a start in use, the output is NaN and the sum is kept
 *
 * @verifies nffwfun-calc-6@1
 */
TEST calculus_test_limit_nan(
    void)
{
    ASSERT_EQ(0, calculus_test_load_module("la", "int_limit_f", "@reset @start @min @max"));
    calculus_test_limit(false, NAN, -4.0f, 4.0f);
    ASSERT_IN_RANGE(2.0f, calculus_test_run(2000.0f), CALCULUS_TEST_TOL);
    ASSERT_IN_RANGE(2.0f, calculus_test_run(NAN), CALCULUS_TEST_TOL);
    ASSERT_IN_RANGE(2.0f, calculus_test_run(INFINITY), CALCULUS_TEST_TOL);
    ASSERT_IN_RANGE(2.0f, calculus_test_run(-INFINITY), CALCULUS_TEST_TOL);
    calculus_test_limit(false, 0.0f, NAN, 4.0f);
    ASSERT(isnan(calculus_test_run(1000.0f)) && calculus_test_ran());
    calculus_test_limit(false, 0.0f, -4.0f, NAN);
    ASSERT(isnan(calculus_test_run(NAN)) && calculus_test_ran());
    calculus_test_limit(true, NAN, -4.0f, 4.0f);
    ASSERT(isnan(calculus_test_run(1000.0f)) && calculus_test_ran());
    calculus_test_limit(false, NAN, -4.0f, 4.0f);
    ASSERT_IN_RANGE(3.0f, calculus_test_run(1000.0f), CALCULUS_TEST_TOL);
    PASS();
}

/* An infinity as a limit sets none. A sum that overflows shows, and does not stay */
TEST calculus_test_limit_infinite(
    void)
{
    ASSERT_EQ(0, calculus_test_load_module("li", "int_limit_f", "@reset @start @min @max"));
    calculus_test_limit(false, 0.0f, -INFINITY, INFINITY);
    ASSERT_IN_RANGE(100.0f, calculus_test_run(100000.0f), 1e-2f);
    calculus_test_limit(true, INFINITY, -INFINITY, INFINITY);
    ASSERT_EQ(INFINITY, calculus_test_run(0.0f));
    calculus_test_limit(false, 0.0f, -INFINITY, INFINITY);
    ASSERT_IN_RANGE(99.0f, calculus_test_run(-1000.0f), 1e-2f);
    calculus_test_limit(true, INFINITY, -INFINITY, 5.0f);
    ASSERT_EQ(5.0f, calculus_test_run(0.0f));
    PASS();
}

/* A step of 1e-8, a third of the last digit of a sum from 0.25 to 0.5 */
#define CALCULUS_TEST_SMALL 1e-5f

/**
 * Checks that ten small steps change a sum of 0.4 by their sum, which each alone does not
 */
static enum greatest_test_res calculus_test_small_steps(
    void)
{
    float start = calculus_test_run(400.0f);
    int i;

    ASSERT_IN_RANGE(0.4f, start, CALCULUS_TEST_TOL);
    ASSERT_EQ(start, calculus_test_run(CALCULUS_TEST_SMALL));
    for (i = 1; i < 10; i++) {
        calculus_test_run(CALCULUS_TEST_SMALL);
    }
    ASSERT_IN_RANGE(1e-7, (double) *calculus_test_out - (double) start, 2e-8);
    PASS();
}

/* Each integrator keeps the steps that are too small for its sum */
TEST calculus_test_small(
    void)
{
    ASSERT_EQ(0, calculus_test_load_module("si", "int_f", ""));
    CHECK_CALL(calculus_test_small_steps());
    ASSERT_EQ(0, calculus_test_load("sw", "0 4"));
    CHECK_CALL(calculus_test_small_steps());
    ASSERT_EQ(0, calculus_test_load_module("sl", "int_limit_f", "@reset @start @min @max"));
    calculus_test_limit(false, 0.0f, -4.0f, 4.0f);
    CHECK_CALL(calculus_test_small_steps());
    PASS();
}

/* A skipped run keeps the lost part: two small steps change the sum, also with the skipped run between them */
TEST calculus_test_small_skipped(
    void)
{
    float start;

    ASSERT_EQ(0, calculus_test_load_module("ki", "int_f", ""));
    start = calculus_test_run(400.0f);
    ASSERT_EQ(start, calculus_test_run(CALCULUS_TEST_SMALL));
    ASSERT_EQ(start, calculus_test_run(NAN));
    ASSERT_EQ(start, calculus_test_run(INFINITY));
    ASSERT_GT(calculus_test_run(CALCULUS_TEST_SMALL), start);

    ASSERT_EQ(0, calculus_test_load("kw", "0 4"));
    start = calculus_test_run(400.0f);
    ASSERT_EQ(start, calculus_test_run(CALCULUS_TEST_SMALL));
    ASSERT_EQ(start, calculus_test_run(NAN));
    ASSERT_EQ(start, calculus_test_run(INFINITY));
    ASSERT_GT(calculus_test_run(CALCULUS_TEST_SMALL), start);

    ASSERT_EQ(0, calculus_test_load_module("kl", "int_limit_f", "@reset @start @min @max"));
    calculus_test_limit(false, 0.0f, -4.0f, 4.0f);
    start = calculus_test_run(400.0f);
    ASSERT_EQ(start, calculus_test_run(CALCULUS_TEST_SMALL));
    ASSERT_EQ(start, calculus_test_run(NAN));
    calculus_test_limit(false, 0.0f, -4.0f, NAN);
    ASSERT(isnan(calculus_test_run(0.0f)) && calculus_test_ran());
    calculus_test_limit(false, 0.0f, -4.0f, 4.0f);
    ASSERT_GT(calculus_test_run(CALCULUS_TEST_SMALL), start);
    PASS();
}

/* A limit and a reset end the lost part: one small step after them does not change the sum */
TEST calculus_test_small_cleared(
    void)
{
    ASSERT_EQ(0, calculus_test_load_module("cl", "int_limit_f", "@reset @start @min @max"));
    calculus_test_limit(false, 0.3f, -4.0f, 4.0f);
    calculus_test_run(400.0f);
    calculus_test_run(CALCULUS_TEST_SMALL);
    calculus_test_limit(false, 0.3f, -4.0f, 0.3f);
    ASSERT_EQ(0.3f, calculus_test_run(0.0f));
    calculus_test_limit(false, 0.3f, -4.0f, 4.0f);
    ASSERT_EQ(0.3f, calculus_test_run(CALCULUS_TEST_SMALL));

    calculus_test_limit(true, 0.3f, -4.0f, 4.0f);
    ASSERT_EQ(0.3f, calculus_test_run(0.0f));
    calculus_test_limit(false, 0.3f, -4.0f, 4.0f);
    ASSERT_EQ(0.3f, calculus_test_run(CALCULUS_TEST_SMALL));
    PASS();
}

/* The lost part goes along at a wrap: a step of 1e-7 shows in the sum near 0.5, not in that near 3.5 */
TEST calculus_test_small_wrap(
    void)
{
    double step;
    double sum;

    ASSERT_EQ(0, calculus_test_load("w1", "0 4"));
    step = calculus_test_run(1000.0f);
    ASSERT_EQ(0, calculus_test_load("w2", "0 4"));
    sum = calculus_test_run(3500.0f);
    ASSERT_EQ((float) sum, calculus_test_run(1e-4f));
    ASSERT_IN_RANGE(sum + (double) 1e-7f + step - (double) 4.0f, (double) calculus_test_run(1000.0f), 4e-8);
    PASS();
}

/* A sum just below max rounds up to it and restarts at min; the lost part does not take it back without a step */
TEST calculus_test_small_bound(
    void)
{
    float sum;

    ASSERT_EQ(0, calculus_test_load("wb", "0 4"));
    sum = calculus_test_run(3999.9f);
    ASSERT_IN_RANGE(3.9999f, sum, CALCULUS_TEST_TOL);
    ASSERT_EQ(0.0f, calculus_test_run((4.0f - sum - 9e-8f) * 1000.0f));
    ASSERT_EQ(0.0f, calculus_test_run(0.0f));
    PASS();
}

/**
 * int_f skips a step that is not finite or that makes the sum overflow, and the next one adds to the held sum
 *
 * @verifies nffwfun-calc-6@1
 */
TEST calculus_test_int_not_finite(
    void)
{
    ASSERT_EQ(0, calculus_test_load_module("ni", "int_f", ""));
    ASSERT_EQ(0.0f, calculus_test_run(NAN));
    ASSERT_EQ(0.0f, calculus_test_run(INFINITY));
    ASSERT_IN_RANGE(2.0f, calculus_test_run(2000.0f), CALCULUS_TEST_TOL);
    ASSERT_IN_RANGE(2.0f, calculus_test_run(NAN), CALCULUS_TEST_TOL);
    ASSERT_IN_RANGE(2.0f, calculus_test_run(INFINITY), CALCULUS_TEST_TOL);
    ASSERT_IN_RANGE(2.0f, calculus_test_run(-INFINITY), CALCULUS_TEST_TOL);
    ASSERT_IN_RANGE(3.0f, calculus_test_run(1000.0f), CALCULUS_TEST_TOL);
    PASS();
}

/* The step is finite and the sum is not. The sum starts at the largest float, since steps to there take 1000 runs */
TEST calculus_test_int_overflow(
    void)
{
    ASSERT_EQ(0, calculus_test_load_module("no", "int_f", ""));
    *(float *) calculus_test_out = FLT_MAX;
    ASSERT_EQ(FLT_MAX, calculus_test_run(FLT_MAX));
    ASSERT_LT(calculus_test_run(-FLT_MAX), FLT_MAX);
    ASSERT_GT(*calculus_test_out, 0.99f * FLT_MAX);
    PASS();
}

/* The period of the schedule, the cut-off frequency and the link reach the filter, which derivative_test.c checks */
TEST calculus_test_derivative(
    void)
{
    ASSERT_EQ(0, calculus_test_load_module("dr", "der_f", "125.66371"));
    ASSERT_EQ(0.0f, *calculus_test_out);
    ASSERT_EQ(0.0f, calculus_test_run(5.0f));
    ASSERT_IN_RANGE(118.1f, calculus_test_run(6.0f), 0.2f);
    ASSERT_IN_RANGE(0.8819f * 118.1f, calculus_test_run(6.0f), 0.2f);
    ASSERT_IN_RANGE(0.8819f * 118.1f, calculus_test_run(NAN), 0.2f);
    ASSERT_IN_RANGE(0.7777f * 118.1f, calculus_test_run(6.0f), 0.2f);

    ASSERT_EQ(-1, calculus_test_load_module("d0", "der_f", "0"));
    ASSERT_STR_EQ("Bad cutoff, need > 0", identity_get_load_reason());
    ASSERT_EQ(-1, calculus_test_load_module("dn", "der_f", "-20"));
    ASSERT_STR_EQ("Bad cutoff, need > 0", identity_get_load_reason());
    PASS();
}

SUITE(calculus_suite)
{
    RUN_TEST(calculus_test_sum);
    RUN_TEST(calculus_test_start);
    RUN_TEST(calculus_test_wrap_up);
    RUN_TEST(calculus_test_bounds);
    RUN_TEST(calculus_test_wrap_down);
    RUN_TEST(calculus_test_big_step);
    RUN_TEST(calculus_test_step_limit);
    RUN_TEST(calculus_test_hold);
    RUN_TEST(calculus_test_many_steps);
    RUN_TEST(calculus_test_bad_range);
    RUN_TEST(calculus_test_limit_windup);
    RUN_TEST(calculus_test_limit_moves);
    RUN_TEST(calculus_test_limit_reset);
    RUN_TEST(calculus_test_limit_no_start);
    RUN_TEST(calculus_test_limit_nan);
    RUN_TEST(calculus_test_limit_infinite);
    RUN_TEST(calculus_test_small);
    RUN_TEST(calculus_test_small_skipped);
    RUN_TEST(calculus_test_small_cleared);
    RUN_TEST(calculus_test_small_wrap);
    RUN_TEST(calculus_test_small_bound);
    RUN_TEST(calculus_test_int_not_finite);
    RUN_TEST(calculus_test_int_overflow);
    RUN_TEST(calculus_test_derivative);
}

GREATEST_MAIN_DEFS();

static void calculus_test_task(
    void *storage)
{
    if (!test_disk_start()) {
        fprintf(stderr, "[test error]: Cannot set up\n");
        exit(EXIT_FAILURE);
    }
    RUN_SUITE(calculus_suite);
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
    RTOS_TASK_SYSTEM(MAIN, NULL, calculus_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
