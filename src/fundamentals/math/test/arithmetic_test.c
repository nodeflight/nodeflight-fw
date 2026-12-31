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
 * Checks add_f, map_f, min_f, max_f and clamp_f through a configuration: the inputs are parameters written between the runs of
 * a schedule, the output is read from the link. The tests run in a task of the RTOS, as the schedule runs in tasks.
 */

#include "core/scheduler.h"
#include "core/module.h"
#include "core/identity.h"
#include "core/link.h"
#include "core/param.h"
#include "core/test/test_disk.h"

#include "integration/rtos.h"

#include "greatest.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ARITHMETIC_TEST_WAIT_TICKS 20

static const float *arithmetic_test_out;
static uint32_t arithmetic_test_runs;

/**
 * Loads a stage with the schedule `<stage>_s`, the parameters `v`, `w` and `x` as inputs and the line
 * `mod m <module> <stage>_s @v <args>`; returns the result of the load
 */
static int arithmetic_test_load(
    const char *stage,
    const char *module,
    const char *args)
{
    char cfg[256];
    const float *out = NULL;
    char reason[IDENTITY_REASON_SIZE];

    snprintf(
        cfg,
        sizeof(cfg),
        "begin %s 0.1\n"
        "sch %s_s 0\n"
        "mod - sch_manual %s_s 1\n"
        "var v float 0\n"
        "var w float 0\n"
        "var x float 0\n"
        "mod m %s %s_s @v %s\n"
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
    if (lk_request("m.out", LK_TYPE_FLOAT, (const void **) &out) < 0 || lk_connect(reason) < 0) {
        return -1;
    }
    arithmetic_test_out = out;
    arithmetic_test_runs = 0;
    return 0;
}

/**
 * Writes the input parameter, runs the schedule once and waits for the run
 */
static bool arithmetic_test_run(
    const char *stage,
    float in)
{
    char name[32];
    sc_t *sched;
    sc_timing_t timing;
    param_value_t value = {.f = in};

    snprintf(name, sizeof(name), "%s_s", stage);
    sched = sc_get(name);
    if (sched == NULL || param_set_value(param_get("v"), LK_TYPE_FLOAT, value) < 0) {
        return false;
    }
    sc_trigger(sched);
    rtos_delay(ARITHMETIC_TEST_WAIT_TICKS);
    sc_get_timing(sched, &timing);
    arithmetic_test_runs++;
    return timing.runs == arithmetic_test_runs;
}

TEST arithmetic_test_map_ascending(
    void)
{
    ASSERT_EQ(0, arithmetic_test_load("ma", "map_f", "-9.5 9.5 -1 1"));
    ASSERT_EQ(0.0f, *arithmetic_test_out);
    ASSERT(arithmetic_test_run("ma", 0.0f));
    ASSERT_EQ(0.0f, *arithmetic_test_out);
    ASSERT(arithmetic_test_run("ma", 4.75f));
    ASSERT_IN_RANGE(0.5f, *arithmetic_test_out, 1e-6f);
    ASSERT(arithmetic_test_run("ma", 9.5f));
    ASSERT_IN_RANGE(1.0f, *arithmetic_test_out, 1e-6f);
    ASSERT(arithmetic_test_run("ma", 100.0f));
    ASSERT_EQ(1.0f, *arithmetic_test_out);
    ASSERT(arithmetic_test_run("ma", -100.0f));
    ASSERT_EQ(-1.0f, *arithmetic_test_out);
    ASSERT(arithmetic_test_run("ma", INFINITY));
    ASSERT_EQ(1.0f, *arithmetic_test_out);
    ASSERT(arithmetic_test_run("ma", -INFINITY));
    ASSERT_EQ(-1.0f, *arithmetic_test_out);
    PASS();
}

/* Offset input, inverted output */
TEST arithmetic_test_map_inverted(
    void)
{
    ASSERT_EQ(0, arithmetic_test_load("mi", "map_f", "20 40 1 -1"));
    ASSERT(arithmetic_test_run("mi", 20.0f));
    ASSERT_IN_RANGE(1.0f, *arithmetic_test_out, 1e-6f);
    ASSERT(arithmetic_test_run("mi", 30.0f));
    ASSERT_IN_RANGE(0.0f, *arithmetic_test_out, 1e-6f);
    ASSERT(arithmetic_test_run("mi", 40.0f));
    ASSERT_IN_RANGE(-1.0f, *arithmetic_test_out, 1e-6f);
    ASSERT(arithmetic_test_run("mi", 0.0f));
    ASSERT_EQ(1.0f, *arithmetic_test_out);
    ASSERT(arithmetic_test_run("mi", 100.0f));
    ASSERT_EQ(-1.0f, *arithmetic_test_out);
    PASS();
}

/* in_min greater than in_max inverts the mapping as well */
TEST arithmetic_test_map_in_descending(
    void)
{
    ASSERT_EQ(0, arithmetic_test_load("md", "map_f", "10 0 0 100"));
    ASSERT(arithmetic_test_run("md", 10.0f));
    ASSERT_EQ(0.0f, *arithmetic_test_out);
    ASSERT(arithmetic_test_run("md", 2.5f));
    ASSERT_IN_RANGE(75.0f, *arithmetic_test_out, 1e-4f);
    PASS();
}

/**
 * A NaN stays visible, also with an inverted output, and leaves no trace in the next run
 *
 * @verifies nffwfun-calc-5@1
 */
TEST arithmetic_test_map_nan(
    void)
{
    ASSERT_EQ(0, arithmetic_test_load("mn", "map_f", "0 1 5 2"));
    ASSERT(arithmetic_test_run("mn", 0.5f));
    ASSERT_IN_RANGE(3.5f, *arithmetic_test_out, 1e-6f);
    /* Parameters refuse a NaN, so the input is set through the pointer */
    *(float *) param_get_value_ptr(param_get("v")) = NAN;
    sc_trigger(sc_get("mn_s"));
    rtos_delay(ARITHMETIC_TEST_WAIT_TICKS);
    arithmetic_test_runs++;
    ASSERT(isnan(*arithmetic_test_out));
    ASSERT(arithmetic_test_run("mn", 0.5f));
    ASSERT_IN_RANGE(3.5f, *arithmetic_test_out, 1e-6f);
    PASS();
}

/* The limits are constants, and the loader reads no NaN: none of the four reaches the module */
TEST arithmetic_test_map_nan_limit(
    void)
{
    ASSERT_EQ(-1, arithmetic_test_load("n1", "map_f", "nan 1 5 2"));
    ASSERT_STR_EQ("Bad float nan", identity_get_load_reason());
    ASSERT_EQ(-1, arithmetic_test_load("n2", "map_f", "0 nan 5 2"));
    ASSERT_STR_EQ("Bad float nan", identity_get_load_reason());
    ASSERT_EQ(-1, arithmetic_test_load("n3", "map_f", "0 1 nan 2"));
    ASSERT_STR_EQ("Bad float nan", identity_get_load_reason());
    ASSERT_EQ(-1, arithmetic_test_load("n4", "map_f", "0 1 5 nan"));
    ASSERT_STR_EQ("Bad float nan", identity_get_load_reason());
    PASS();
}

TEST arithmetic_test_map_empty_range(
    void)
{
    ASSERT_EQ(-1, arithmetic_test_load("me", "map_f", "3 3 0 1"));
    ASSERT_EQ(IDENTITY_LOAD_STOP_CONFIG, identity_get_load_state());
    ASSERT_STR_EQ("Empty input range", identity_get_load_reason());
    PASS();
}

SUITE(arithmetic_map)
{
    RUN_TEST(arithmetic_test_map_ascending);
    RUN_TEST(arithmetic_test_map_inverted);
    RUN_TEST(arithmetic_test_map_in_descending);
    RUN_TEST(arithmetic_test_map_nan);
    RUN_TEST(arithmetic_test_map_nan_limit);
    RUN_TEST(arithmetic_test_map_empty_range);
}

/**
 * Sets the three input parameters, runs the schedule once and returns the output. Parameters refuse a NaN and an
 * infinity, so the inputs are set through the pointers.
 */
static float arithmetic_test_eval(
    const char *schedule,
    float v,
    float w,
    float x)
{
    *(float *) param_get_value_ptr(param_get("v")) = v;
    *(float *) param_get_value_ptr(param_get("w")) = w;
    *(float *) param_get_value_ptr(param_get("x")) = x;
    sc_trigger(sc_get(schedule));
    rtos_delay(ARITHMETIC_TEST_WAIT_TICKS);
    return *arithmetic_test_out;
}

/**
 * @verifies nffwplt-par-1@1
 *
 * @verifies nffwfun-calc-5@1
 */
TEST arithmetic_test_min(
    void)
{
    ASSERT_EQ(0, arithmetic_test_load("mi2", "min_f", "@w"));
    ASSERT_EQ(0.0f, *arithmetic_test_out);
    ASSERT_EQ(-2.0f, arithmetic_test_eval("mi2_s", -2.0f, 3.0f, 0.0f));
    ASSERT_EQ(-2.0f, arithmetic_test_eval("mi2_s", 3.0f, -2.0f, 0.0f));
    ASSERT_EQ(4.0f, arithmetic_test_eval("mi2_s", 4.0f, 4.0f, 0.0f));
    ASSERT_EQ(1.0f, arithmetic_test_eval("mi2_s", INFINITY, 1.0f, 0.0f));
    ASSERT_EQ(-INFINITY, arithmetic_test_eval("mi2_s", 1.0f, -INFINITY, 0.0f));
    ASSERT_EQ(INFINITY, arithmetic_test_eval("mi2_s", INFINITY, INFINITY, 0.0f));
    ASSERT(isnan(arithmetic_test_eval("mi2_s", NAN, 1.0f, 0.0f)));
    ASSERT(isnan(arithmetic_test_eval("mi2_s", 1.0f, NAN, 0.0f)));
    ASSERT(isnan(arithmetic_test_eval("mi2_s", NAN, NAN, 0.0f)));
    ASSERT(isnan(arithmetic_test_eval("mi2_s", NAN, -INFINITY, 0.0f)));
    /* No memory: the run after a NaN gives a value again */
    ASSERT_EQ(1.0f, arithmetic_test_eval("mi2_s", 1.0f, 2.0f, 0.0f));
    PASS();
}

/* @verifies nffwfun-calc-5@1 */
TEST arithmetic_test_max(
    void)
{
    ASSERT_EQ(0, arithmetic_test_load("ma2", "max_f", "@w"));
    ASSERT_EQ(0.0f, *arithmetic_test_out);
    ASSERT_EQ(3.0f, arithmetic_test_eval("ma2_s", -2.0f, 3.0f, 0.0f));
    ASSERT_EQ(3.0f, arithmetic_test_eval("ma2_s", 3.0f, -2.0f, 0.0f));
    ASSERT_EQ(-4.0f, arithmetic_test_eval("ma2_s", -4.0f, -4.0f, 0.0f));
    ASSERT_EQ(INFINITY, arithmetic_test_eval("ma2_s", 1.0f, INFINITY, 0.0f));
    ASSERT_EQ(1.0f, arithmetic_test_eval("ma2_s", -INFINITY, 1.0f, 0.0f));
    ASSERT_EQ(-INFINITY, arithmetic_test_eval("ma2_s", -INFINITY, -INFINITY, 0.0f));
    ASSERT(isnan(arithmetic_test_eval("ma2_s", NAN, 1.0f, 0.0f)));
    ASSERT(isnan(arithmetic_test_eval("ma2_s", 1.0f, NAN, 0.0f)));
    ASSERT(isnan(arithmetic_test_eval("ma2_s", NAN, NAN, 0.0f)));
    ASSERT(isnan(arithmetic_test_eval("ma2_s", INFINITY, NAN, 0.0f)));
    ASSERT_EQ(2.0f, arithmetic_test_eval("ma2_s", 1.0f, 2.0f, 0.0f));
    PASS();
}

TEST arithmetic_test_clamp(
    void)
{
    ASSERT_EQ(0, arithmetic_test_load("cl", "clamp_f", "@w @x"));
    ASSERT_EQ(0.0f, *arithmetic_test_out);
    ASSERT_EQ(0.5f, arithmetic_test_eval("cl_s", 0.5f, -1.0f, 2.0f));
    ASSERT_EQ(-1.0f, arithmetic_test_eval("cl_s", -1.5f, -1.0f, 2.0f));
    ASSERT_EQ(2.0f, arithmetic_test_eval("cl_s", 2.5f, -1.0f, 2.0f));
    ASSERT_EQ(-1.0f, arithmetic_test_eval("cl_s", -1.0f, -1.0f, 2.0f));
    ASSERT_EQ(2.0f, arithmetic_test_eval("cl_s", 2.0f, -1.0f, 2.0f));
    ASSERT_EQ(2.0f, arithmetic_test_eval("cl_s", INFINITY, -1.0f, 2.0f));
    ASSERT_EQ(-1.0f, arithmetic_test_eval("cl_s", -INFINITY, -1.0f, 2.0f));
    /* Equal limits, and limits that set no limit */
    ASSERT_EQ(3.0f, arithmetic_test_eval("cl_s", 7.0f, 3.0f, 3.0f));
    ASSERT_EQ(7.0f, arithmetic_test_eval("cl_s", 7.0f, -INFINITY, INFINITY));
    PASS();
}

/* min greater than max gives max, with the input below, between and above the limits */
TEST arithmetic_test_clamp_crossed(
    void)
{
    const float max = 0.4f;
    const float min = nextafterf(max, 1.0f);

    ASSERT_EQ(0, arithmetic_test_load("cc", "clamp_f", "@w @x"));
    ASSERT_EQ(-1.0f, arithmetic_test_eval("cc_s", -5.0f, 2.0f, -1.0f));
    ASSERT_EQ(-1.0f, arithmetic_test_eval("cc_s", 0.0f, 2.0f, -1.0f));
    ASSERT_EQ(-1.0f, arithmetic_test_eval("cc_s", 5.0f, 2.0f, -1.0f));
    ASSERT_EQ(-INFINITY, arithmetic_test_eval("cc_s", 0.0f, INFINITY, -INFINITY));
    /* One step of float, as a rounding error gives */
    ASSERT(min > max);
    ASSERT_EQ(max, arithmetic_test_eval("cc_s", 0.0f, min, max));
    ASSERT_EQ(max, arithmetic_test_eval("cc_s", max, min, max));
    ASSERT_EQ(max, arithmetic_test_eval("cc_s", min, min, max));
    ASSERT_EQ(max, arithmetic_test_eval("cc_s", 1.0f, min, max));
    PASS();
}

/* @verifies nffwfun-calc-5@1 */
TEST arithmetic_test_clamp_nan(
    void)
{
    ASSERT_EQ(0, arithmetic_test_load("ci", "clamp_f", "@w @x"));
    /* A NaN at the input or at one limit, also while the other limit applies */
    ASSERT(isnan(arithmetic_test_eval("ci_s", NAN, -1.0f, 2.0f)));
    ASSERT(isnan(arithmetic_test_eval("ci_s", NAN, 2.0f, -1.0f)));
    ASSERT(isnan(arithmetic_test_eval("ci_s", 5.0f, NAN, 2.0f)));
    ASSERT(isnan(arithmetic_test_eval("ci_s", -5.0f, -1.0f, NAN)));
    ASSERT(isnan(arithmetic_test_eval("ci_s", 0.0f, NAN, NAN)));
    ASSERT_EQ(2.0f, arithmetic_test_eval("ci_s", 5.0f, -1.0f, 2.0f));
    PASS();
}

SUITE(arithmetic_limits)
{
    RUN_TEST(arithmetic_test_min);
    RUN_TEST(arithmetic_test_max);
    RUN_TEST(arithmetic_test_clamp);
    RUN_TEST(arithmetic_test_clamp_crossed);
    RUN_TEST(arithmetic_test_clamp_nan);
}

#define ARITHMETIC_TEST_V4 " @v @v @v @v"
/* With `mod`, the name, the type and the schedule, 28 inputs make the 32 words of a line */
#define ARITHMETIC_TEST_V28                                                                                           \
    ARITHMETIC_TEST_V4 ARITHMETIC_TEST_V4 ARITHMETIC_TEST_V4 ARITHMETIC_TEST_V4 ARITHMETIC_TEST_V4 ARITHMETIC_TEST_V4 \
        ARITHMETIC_TEST_V4

/**
 * No input, one, two and as many as the line holds; a link to a later line, which resolves at the end of the stage
 *
 * @verifies nffwplt-link-1@1
 */
TEST arithmetic_test_add(
    void)
{
    static const char text[] = "begin ad 0.1\n"
                               "sch ad_s 0\n"
                               "mod - sch_manual ad_s 1\n"
                               "var v float 1.5\n"
                               "var w float -4\n"
                               "mod n0 add_f ad_s\n"
                               "mod n1 add_f ad_s @v\n"
                               "mod n2 add_f ad_s @v @w\n"
                               "mod n28 add_f ad_s" ARITHMETIC_TEST_V28 "\n"
                               "mod n3 add_f ad_s n1.out n4.out n2.out\n"
                               "mod n4 add_f ad_s @w @w @w @v\n"
                               "end ad\n";
    static const struct {
        const char *name;
        float out;
    } sums[] = {{"n0.out", 0.0f}, {"n1.out", 1.5f}, {"n2.out", -2.5f}, {"n28.out", 42.0f}, {"n4.out", -10.5f}};
    const float *n3;
    const float *out;
    lk_type_t type;
    unsigned int i;

    ASSERT_EQ(0, test_disk_load(text, strlen(text)));
    for (i = 0; i < sizeof(sums) / sizeof(sums[0]); i++) {
        ASSERT_EQ(0.0f, *(const float *) lk_find(sums[i].name, &type));
    }
    n3 = lk_find("n3.out", &type);
    sc_trigger(sc_get("ad_s"));
    rtos_delay(ARITHMETIC_TEST_WAIT_TICKS);
    for (i = 0; i < sizeof(sums) / sizeof(sums[0]); i++) {
        out = lk_find(sums[i].name, &type);
        ASSERT_EQ(sums[i].out, *out);
    }
    /* n4 runs after n3, so its value comes with the next run */
    ASSERT_EQ(-1.0f, *n3);
    sc_trigger(sc_get("ad_s"));
    rtos_delay(ARITHMETIC_TEST_WAIT_TICKS);
    ASSERT_EQ(-11.5f, *n3);
    PASS();
}

TEST arithmetic_test_add_too_many(
    void)
{
    static const char text[] = "begin am 0.1\n"
                               "sch am_s 0\n"
                               "var v float 1.5\n"
                               "mod m add_f am_s" ARITHMETIC_TEST_V28 " @v\n"
                               "end am\n";

    ASSERT_EQ(-1, test_disk_load(text, strlen(text)));
    ASSERT_EQ(IDENTITY_LOAD_STOP_CONFIG, identity_get_load_state());
    ASSERT_STR_EQ("Words >32", identity_get_load_reason());
    PASS();
}

/**
 * A NaN at each input of the operations gives a NaN, and the next run a number again
 *
 * @verifies nffwfun-calc-5@1
 */
TEST arithmetic_test_operations_nan(
    void)
{
    static const char text[] = "begin on 0.1\n"
                               "sch on_s 0\n"
                               "mod - sch_manual on_s 1000\n"
                               "var v float 6\n"
                               "var w float 2\n"
                               "mod add add_f on_s @v @w\n"
                               "mod sub sub_f on_s @v @w\n"
                               "mod mul mul_f on_s @v @w\n"
                               "mod div div_f on_s @v @w\n"
                               "mod neg neg_f on_s @v\n"
                               "end on\n";
    static const struct {
        const char *name;
        float out;
        bool uses_w;
    } nodes[] = {
        {"add.out", 8.0f, true},
        {"sub.out", 4.0f, true},
        {"mul.out", 12.0f, true},
        {"div.out", 3.0f, true},
        {"neg.out", -6.0f, false},
    };
    static const struct {
        float v;
        float w;
    } inputs[] = {{6.0f, 2.0f}, {NAN, 2.0f}, {6.0f, NAN}, {6.0f, 2.0f}};
    unsigned int i;
    unsigned int k;
    lk_type_t type;

    ASSERT_EQ(0, test_disk_load(text, strlen(text)));
    for (i = 0; i < sizeof(inputs) / sizeof(inputs[0]); i++) {
        *(float *) param_get_value_ptr(param_get("v")) = inputs[i].v;
        *(float *) param_get_value_ptr(param_get("w")) = inputs[i].w;
        sc_trigger(sc_get("on_s"));
        rtos_delay(ARITHMETIC_TEST_WAIT_TICKS);
        for (k = 0; k < sizeof(nodes) / sizeof(nodes[0]); k++) {
            float out = *(const float *) lk_find(nodes[k].name, &type);

            if (isnan(inputs[i].v) || (isnan(inputs[i].w) && nodes[k].uses_w)) {
                ASSERTm(nodes[k].name, isnan(out));
            } else {
                ASSERT_EQm(nodes[k].name, nodes[k].out, out);
            }
        }
    }
    PASS();
}

SUITE(arithmetic_add)
{
    RUN_TEST(arithmetic_test_operations_nan);
    RUN_TEST(arithmetic_test_add);
    RUN_TEST(arithmetic_test_add_too_many);
}

GREATEST_MAIN_DEFS();

static void arithmetic_test_task(
    void *storage)
{
    if (!test_disk_start()) {
        fprintf(stderr, "[test error]: Cannot set up\n");
        exit(EXIT_FAILURE);
    }
    RUN_SUITE(arithmetic_map);
    RUN_SUITE(arithmetic_limits);
    RUN_SUITE(arithmetic_add);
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
    RTOS_TASK_SYSTEM(MAIN, NULL, arithmetic_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
