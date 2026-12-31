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
 * Checks the modules of logic.c through a configuration: the inputs are parameters written between the runs of a
 * schedule, the outputs are read from the links. The tests run in a task of the RTOS, as the schedule runs in tasks.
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

#define LOGIC_TEST_WAIT_TICKS 20

/**
 * Loads a stage with the schedule <stage>_s and the given lines, which come after the schedule; returns the result of
 * the load
 */
static int logic_test_load(
    const char *stage,
    const char *lines)
{
    char cfg[512];

    snprintf(
        cfg,
        sizeof(cfg),
        "begin %s 0.1\n"
        "sch %s_s 0\n"
        "mod - sch_manual %s_s 1\n"
        "%s"
        "end %s\n",
        stage,
        stage,
        stage,
        lines,
        stage);
    return test_disk_load(cfg, strlen(cfg));
}

/**
 * Returns the bool link name, or NULL
 */
static const bool *logic_test_link(
    const char *name)
{
    lk_type_t type;
    const void *value = lk_find(name, &type);

    return (value != NULL && type == LK_TYPE_BOOL) ? value : NULL;
}

/**
 * Runs a schedule once and waits for the run
 */
static bool logic_test_run(
    const char *schedule)
{
    sc_t *sched = sc_get(schedule);
    sc_timing_t before;
    sc_timing_t after;

    sc_get_timing(sched, &before);
    sc_trigger(sched);
    rtos_delay(LOGIC_TEST_WAIT_TICKS);
    sc_get_timing(sched, &after);
    return after.runs == before.runs + 1;
}

/* All combinations of the operands; the outputs are false before the first run */
TEST logic_test_operations(
    void)
{
    const bool *out_and;
    const bool *out_or;
    const bool *out_not;
    bool *a;
    bool *b;
    unsigned int i;

    ASSERT_EQ(
        0,
        logic_test_load(
            "lo",
            "var a bool false\n"
            "var b bool false\n"
            "mod and and_b lo_s @a @b\n"
            "mod or or_b lo_s @a @b\n"
            "mod not not_b lo_s @a\n"));
    out_and = logic_test_link("and.out");
    out_or = logic_test_link("or.out");
    out_not = logic_test_link("not.out");
    ASSERT(out_and != NULL && out_or != NULL && out_not != NULL);
    a = (bool *) param_get_value_ptr(param_get("a"));
    b = (bool *) param_get_value_ptr(param_get("b"));
    ASSERT(!*out_and && !*out_or && !*out_not);

    for (i = 0; i < 4; i++) {
        *a = (i & 1) != 0;
        *b = (i & 2) != 0;
        ASSERT(logic_test_run("lo_s"));
        ASSERT_EQ(i == 3, *out_and);
        ASSERT_EQ(i != 0, *out_or);
        ASSERT_EQ((i & 1) == 0, *out_not);
    }
    PASS();
}

/* One operand and three; the outputs are false before the first run */
TEST logic_test_lists(
    void)
{
    static const char *const names[] = {"and1.out", "or1.out", "and3.out", "or3.out"};
    const bool *out[4];
    bool *in[3];
    unsigned int i;

    ASSERT_EQ(
        0,
        logic_test_load(
            "ll",
            "var a bool false\n"
            "var b bool false\n"
            "var c bool false\n"
            "mod and1 and_b ll_s @a\n"
            "mod or1 or_b ll_s @a\n"
            "mod and3 and_b ll_s @a @b @c\n"
            "mod or3 or_b ll_s @a @b @c\n"));
    for (i = 0; i < 4; i++) {
        out[i] = logic_test_link(names[i]);
        ASSERT(out[i] != NULL && !*out[i]);
    }
    in[0] = (bool *) param_get_value_ptr(param_get("a"));
    in[1] = (bool *) param_get_value_ptr(param_get("b"));
    in[2] = (bool *) param_get_value_ptr(param_get("c"));

    for (i = 0; i < 8; i++) {
        *in[0] = (i & 1) != 0;
        *in[1] = (i & 2) != 0;
        *in[2] = (i & 4) != 0;
        ASSERT(logic_test_run("ll_s"));
        ASSERT_EQ((i & 1) != 0, *out[0]);
        ASSERT_EQ((i & 1) != 0, *out[1]);
        ASSERT_EQ(i == 7, *out[2]);
        ASSERT_EQ(i != 0, *out[3]);
    }
    PASS();
}

/* Level 0.5 and hysteresis 0.5: true above 0.75, false below 0.25; both bounds belong to the interval that keeps */
TEST logic_test_threshold(
    void)
{
    static const struct {
        float in;
        bool out;
    } steps[] = {
        {0.5f, false},
        {0.75f, false},
        {0.8f, true},
        {0.75f, true},
        {0.25f, true},
        {0.2f, false},
        {0.25f, false},
        {INFINITY, true},
        {0.5f, true},
        {NAN, false},
        {0.5f, false},
        {1.0f, true},
        {-INFINITY, false},
    };
    const bool *out;
    float *in;
    unsigned int i;

    ASSERT_EQ(0, logic_test_load("th", "var v float 1\nmod t threshold_f th_s @v 0.5 0.5\n"));
    out = logic_test_link("t.out");
    ASSERT(out != NULL);
    ASSERT_FALSE(*out);
    /* Parameters refuse a NaN, so the input is set through the pointer */
    in = (float *) param_get_value_ptr(param_get("v"));
    for (i = 0; i < sizeof(steps) / sizeof(steps[0]); i++) {
        *in = steps[i].in;
        ASSERT(logic_test_run("th_s"));
        ASSERT_EQ_FMT((int) steps[i].out, (int) *out, "%d");
    }
    PASS();
}

/* Without hysteresis, only the level itself keeps the output */
TEST logic_test_threshold_no_hysteresis(
    void)
{
    const bool *out;
    float *in;

    ASSERT_EQ(0, logic_test_load("tz", "var w float -1\nmod z threshold_f tz_s @w 0 0\n"));
    out = logic_test_link("z.out");
    ASSERT(out != NULL);
    in = (float *) param_get_value_ptr(param_get("w"));
    *in = 0.0f;
    ASSERT(logic_test_run("tz_s"));
    ASSERT_FALSE(*out);
    *in = 0.001f;
    ASSERT(logic_test_run("tz_s"));
    ASSERT(*out);
    *in = 0.0f;
    ASSERT(logic_test_run("tz_s"));
    ASSERT(*out);
    *in = -0.001f;
    ASSERT(logic_test_run("tz_s"));
    ASSERT_FALSE(*out);
    PASS();
}

/**
 * The chosen input passes unchanged; a NaN or an infinity at the other one has no effect
 *
 * @verifies nffwfun-calc-5@1
 */
TEST logic_test_select(
    void)
{
    static const struct {
        bool sel;
        float on;
        float off;
        float out;
    } steps[] = {
        {true, 1.5f, -2.5f, 1.5f},
        {false, 1.5f, -2.5f, -2.5f},
        {true, 3.0f, NAN, 3.0f},
        {false, NAN, 4.0f, 4.0f},
        {true, NAN, 4.0f, NAN},
        {false, 3.0f, NAN, NAN},
        {true, 3.0f, INFINITY, 3.0f},
        {false, -INFINITY, 4.0f, 4.0f},
        {true, INFINITY, 4.0f, INFINITY},
        {false, 3.0f, -INFINITY, -INFINITY},
        {true, -0.0f, 0.0f, -0.0f},
    };
    lk_type_t type;
    const float *out;
    bool *sel;
    float *on;
    float *off;
    unsigned int i;

    ASSERT_EQ(
        0,
        logic_test_load(
            "se",
            "var sel bool true\n"
            "var on float 5\n"
            "var off float 6\n"
            "mod s select_f se_s @sel @on @off\n"));
    out = lk_find("s.out", &type);
    ASSERT(out != NULL && type == LK_TYPE_FLOAT);
    ASSERT_EQ(0.0f, *out);
    sel = (bool *) param_get_value_ptr(param_get("sel"));
    /* Parameters refuse a NaN, so the inputs are set through the pointers */
    on = (float *) param_get_value_ptr(param_get("on"));
    off = (float *) param_get_value_ptr(param_get("off"));
    for (i = 0; i < sizeof(steps) / sizeof(steps[0]); i++) {
        *sel = steps[i].sel;
        *on = steps[i].on;
        *off = steps[i].off;
        ASSERT(logic_test_run("se_s"));
        if (isnan(steps[i].out)) {
            ASSERT(isnan(*out));
        } else {
            ASSERT_EQ(steps[i].out, *out);
            ASSERT_EQ(signbit(steps[i].out) != 0, signbit(*out) != 0);
        }
    }
    PASS();
}

/* The output follows while the bool is true and keeps its value while it is false, a NaN and a -0 included */
TEST logic_test_hold_f(
    void)
{
    static const struct {
        bool follow;
        float in;
        float out;
    } steps[] = {
        {false, 7.0f, 0.0f},
        {true, 1.5f, 1.5f},
        {true, -2.5f, -2.5f},
        {false, 4.0f, -2.5f},
        {false, NAN, -2.5f},
        {true, -0.0f, -0.0f},
        {false, 1.0f, -0.0f},
        {true, NAN, NAN},
        {false, 1.0f, NAN},
        {true, INFINITY, INFINITY},
        {false, 0.0f, INFINITY},
        {true, 3.0f, 3.0f},
    };
    lk_type_t type;
    const float *out;
    bool *follow;
    float *in;
    unsigned int i;

    ASSERT_EQ(
        0,
        logic_test_load(
            "hf",
            "var hf_follow bool true\n"
            "var hf_in float 5\n"
            "mod hf hold_f hf_s @hf_in @hf_follow\n"));
    out = lk_find("hf.out", &type);
    ASSERT(out != NULL && type == LK_TYPE_FLOAT);
    ASSERT_EQ(0.0f, *out);
    follow = (bool *) param_get_value_ptr(param_get("hf_follow"));
    /* Parameters refuse a NaN, so the input is set through the pointer */
    in = (float *) param_get_value_ptr(param_get("hf_in"));
    for (i = 0; i < sizeof(steps) / sizeof(steps[0]); i++) {
        *follow = steps[i].follow;
        *in = steps[i].in;
        ASSERT(logic_test_run("hf_s"));
        if (isnan(steps[i].out)) {
            ASSERT(isnan(*out));
        } else {
            ASSERT_EQ(steps[i].out, *out);
            ASSERT_EQ(signbit(steps[i].out) != 0, signbit(*out) != 0);
        }
    }
    PASS();
}

/* The other types; the int has more digits than a float holds */
TEST logic_test_hold_b_i(
    void)
{
    static const struct {
        bool follow;
        bool in_b;
        int32_t in_i;
        bool out_b;
        int32_t out_i;
    } steps[] = {
        {false, true, 5, false, 0},
        {true, true, INT32_MAX, true, INT32_MAX},
        {false, false, 1, true, INT32_MAX},
        {true, false, INT32_MIN + 1, false, INT32_MIN + 1},
        {false, true, 2, false, INT32_MIN + 1},
    };
    lk_type_t type;
    const bool *out_b;
    const int32_t *out_i;
    bool *follow;
    bool *in_b;
    int32_t *in_i;
    unsigned int i;

    ASSERT_EQ(
        0,
        logic_test_load(
            "hb",
            "var hb_follow bool true\n"
            "var hb_in bool true\n"
            "var hi_in int 5\n"
            "mod hb hold_b hb_s @hb_in @hb_follow\n"
            "mod hi hold_i hb_s @hi_in @hb_follow\n"));
    out_b = logic_test_link("hb.out");
    out_i = lk_find("hi.out", &type);
    ASSERT(out_b != NULL && out_i != NULL && type == LK_TYPE_INT);
    ASSERT(!*out_b && *out_i == 0);
    follow = (bool *) param_get_value_ptr(param_get("hb_follow"));
    in_b = (bool *) param_get_value_ptr(param_get("hb_in"));
    in_i = (int32_t *) param_get_value_ptr(param_get("hi_in"));
    for (i = 0; i < sizeof(steps) / sizeof(steps[0]); i++) {
        *follow = steps[i].follow;
        *in_b = steps[i].in_b;
        *in_i = steps[i].in_i;
        ASSERT(logic_test_run("hb_s"));
        ASSERT_EQ(steps[i].out_b, *out_b);
        ASSERT_EQ_FMT((long) steps[i].out_i, (long) *out_i, "%ld");
    }
    PASS();
}

/* Last: a load that stops ends the configuration */
TEST logic_test_threshold_negative_hysteresis(
    void)
{
    ASSERT_EQ(-1, logic_test_load("tn", "var x float 0\nmod n threshold_f tn_s @x 0 -0.1\n"));
    ASSERT_EQ(IDENTITY_LOAD_STOP_CONFIG, identity_get_load_state());
    ASSERT_STR_EQ("Hysteresis <0", identity_get_load_reason());
    PASS();
}

SUITE(logic_suite)
{
    RUN_TEST(logic_test_operations);
    RUN_TEST(logic_test_lists);
    RUN_TEST(logic_test_threshold);
    RUN_TEST(logic_test_threshold_no_hysteresis);
    RUN_TEST(logic_test_select);
    RUN_TEST(logic_test_hold_f);
    RUN_TEST(logic_test_hold_b_i);
    RUN_TEST(logic_test_threshold_negative_hysteresis);
}

GREATEST_MAIN_DEFS();

static void logic_test_task(
    void *storage)
{
    if (!test_disk_start()) {
        fprintf(stderr, "[test error]: Cannot set up\n");
        exit(EXIT_FAILURE);
    }
    RUN_SUITE(logic_suite);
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
    RTOS_TASK_SYSTEM(MAIN, NULL, logic_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
