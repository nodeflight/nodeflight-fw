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
 * Checks the filter modules through a configuration: the input `v` and the frequency `w` are parameters written between
 * the runs of a schedule of 1 kHz. filter_coef_test.c checks the math. The tests run in a task of the RTOS, as the
 * schedule runs in tasks.
 */

#include "core/identity.h"
#include "core/link.h"
#include "core/param.h"
#include "core/scheduler.h"
#include "core/test/test_disk.h"

#include "integration/rtos.h"

#include "greatest.h"

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FILTER_TEST_WAIT_TICKS 200

typedef struct {
    const char *name;
    /* The words after the frequency, for all but the fixed filter with the min behind */
    const char *width;
    /* Output for a constant input of 1, from the first run on */
    float constant;
} filter_test_filter_t;

enum {
    FILTER_TEST_NOTCH = 3,
    FILTER_TEST_BANDPASS
};

static const filter_test_filter_t filter_test_filters[] = {
    {"lowpass", "", 1.0f},
    {"highpass", "", 0.0f},
    {"lowpass2", "", 1.0f},
    [FILTER_TEST_NOTCH] = {"notch", " 30", 1.0f},
    [FILTER_TEST_BANDPASS] = {"bandpass", " 30", 0.0f},
};
#define FILTER_TEST_FILTERS (sizeof(filter_test_filters) / sizeof(filter_test_filters[0]))

static sc_t *filter_test_sched;
static const float *filter_test_fixed;
static const float *filter_test_apply;

/**
 * Loads a stage with the lines; the schedule `<stage>_s` is its own source with a decimation factor that the test never
 * reaches, so only the test triggers it. The source comes last, so the period is not known at the lines
 */
static int filter_test_load(
    const char *stage,
    const char *lines)
{
    char cfg[1024];

    snprintf(
        cfg,
        sizeof(cfg),
        "begin %s 0.1\n"
        "sch %s_s 0\n"
        "var v float 0\n"
        "var w float 0\n"
        "%s"
        "mod - sch_manual %s_s 1000\n"
        "end %s\n",
        stage,
        stage,
        lines,
        stage,
        stage);
    return test_disk_load(cfg, strlen(cfg));
}

/**
 * Loads the fixed filter as `f`, and the pair with a min of a quarter of the frequency, in rad/s, as `c` and `a`
 */
static int filter_test_load_pair(
    const char *stage,
    const filter_test_filter_t *filter,
    int frequency)
{
    char lines[512];
    char name[32];
    lk_type_t type;

    snprintf(
        lines,
        sizeof(lines),
        "mod f %s_f %s_s @v %d%s\n"
        "mod c %s_coef_f %s_s @w%s %d\n"
        "mod a %s_apply_f %s_s @v c.coef\n",
        filter->name,
        stage,
        frequency,
        filter->width,
        filter->name,
        stage,
        filter->width,
        frequency / 4,
        filter->name,
        stage);
    if (filter_test_load(stage, lines) < 0) {
        return -1;
    }
    snprintf(name, sizeof(name), "%s_s", stage);
    filter_test_sched = sc_get(name);
    filter_test_fixed = lk_find("f.out", &type);
    filter_test_apply = lk_find("a.out", &type);
    return 0;
}

/**
 * Runs the schedule once with the input and the frequency, set through the pointers so that a NaN passes
 */
static bool filter_test_run(
    float in,
    float frequency)
{
    sc_timing_t before;
    sc_timing_t after;
    int i;

    *(float *) param_get_value_ptr(param_get("v")) = in;
    *(float *) param_get_value_ptr(param_get("w")) = frequency;
    sc_get_timing(filter_test_sched, &before);
    sc_trigger(filter_test_sched);
    for (i = 0; i < FILTER_TEST_WAIT_TICKS; i++) {
        rtos_delay(1);
        sc_get_timing(filter_test_sched, &after);
        if (after.runs == before.runs + 1) {
            return true;
        }
    }
    return false;
}

/**
 * The pair at the frequency of the fixed filter gives the same output, from the first value on
 *
 * @verifies nffwfun-calc-6@1
 */
TEST filter_test_same(
    const filter_test_filter_t *filter)
{
    char stage[16];
    int i;

    snprintf(stage, sizeof(stage), "s_%s", filter->name);
    ASSERT_EQ(0, filter_test_load_pair(stage, filter, 200));
    ASSERT_EQ(0.0f, *filter_test_fixed);

    /* Skipped before the start */
    ASSERT(filter_test_run(NAN, 200.0f));
    ASSERT_EQ(0.0f, *filter_test_fixed);
    ASSERT_EQ(0.0f, *filter_test_apply);

    for (i = 0; i < 5; i++) {
        ASSERT(filter_test_run(1.0f, 200.0f));
        ASSERT_IN_RANGE(filter->constant, *filter_test_fixed, 1e-6f);
        ASSERT_EQ(*filter_test_fixed, *filter_test_apply);
    }
    for (i = 0; i < 40; i++) {
        float held;

        ASSERT(filter_test_run(cosf(0.3f * (float) i) + ((i & 4) ? 0.5f : 0.0f), 200.0f));
        ASSERT_EQ(*filter_test_fixed, *filter_test_apply);
        held = *filter_test_fixed;
        if (i % 10 == 5) {
            ASSERT(filter_test_run(i % 20 == 5 ? NAN : -INFINITY, 200.0f));
            ASSERT_EQ(held, *filter_test_fixed);
            ASSERT_EQ(held, *filter_test_apply);
        }
    }
    PASS();
}

/**
 * Values close to the limit of a float make the state of an all-pass too large, as the first value and later. The next
 * ordinary value starts the filter again
 */
TEST filter_test_too_large(
    const filter_test_filter_t *filter)
{
    char stage[16];
    int first;
    int i;

    snprintf(stage, sizeof(stage), "l_%s", filter->name);
    ASSERT_EQ(0, filter_test_load_pair(stage, filter, 8));
    for (first = 1; first >= 0; first--) {
        for (i = 0; i < (first ? 1 : 300); i++) {
            ASSERT(filter_test_run(FLT_MAX, 8.0f));
        }
        for (i = 0; i < 3; i++) {
            ASSERT(filter_test_run(1.0f, 8.0f));
            ASSERT_IN_RANGE(filter->constant, *filter_test_fixed, 1e-5f);
            ASSERT_IN_RANGE(filter->constant, *filter_test_apply, 1e-5f);
        }
        ASSERT(filter_test_run(2.0f, 8.0f));
        ASSERT(*filter_test_fixed != filter->constant);
        ASSERT(*filter_test_apply != filter->constant);
    }
    PASS();
}

/**
 * The frequency is limited to min and to 0.45 of the rate; a value that is not finite counts as the last one
 *
 * @verifies nffwfun-calc-7@1
 */
TEST filter_test_frequency(
    const filter_test_filter_t *filter)
{
    static const struct {
        float frequency;
        float same;
    } steps[] = {
        {0.0f, 50.0f},
        {-300.0f, 50.0f},
        {300.0f, 300.0f},
        {NAN, 300.0f},
        {INFINITY, 300.0f},
        {1e9f, 2827.4334f},
        {-INFINITY, 2827.4334f},
        {10.0f, 50.0f},
    };
    char stage[16];
    lk_type_t type;
    const float *coef;
    float expected[4];
    size_t size;
    size_t i;

    snprintf(stage, sizeof(stage), "f_%s", filter->name);
    ASSERT_EQ(0, filter_test_load_pair(stage, filter, 200));
    coef = lk_find("c.coef", &type);
    size = type == LK_TYPE_FLOAT ? 1 : (size_t) (type - LK_TYPE_FLOAT_VECTOR_BASE);
    ASSERT(size <= 4);

    /* Valid from the load on, for min */
    memcpy(expected, coef, size * sizeof(float));
    ASSERT(filter_test_run(1.0f, 50.0f));
    ASSERT_MEM_EQ(expected, coef, size * sizeof(float));

    for (i = 0; i < sizeof(steps) / sizeof(steps[0]); i++) {
        float got[4];

        ASSERT(filter_test_run(1.0f, steps[i].frequency));
        memcpy(got, coef, size * sizeof(float));
        ASSERT(filter_test_run(1.0f, steps[i].same));
        ASSERT_IN_RANGE(coef[0], got[0], 1e-6f);
        ASSERT_IN_RANGE(coef[size - 1], got[size - 1], 1e-6f);
        /* Leaves the last finite value of the step */
        if (i + 1 < sizeof(steps) / sizeof(steps[0]) && !(fabsf(steps[i + 1].frequency) <= 1e30f)) {
            ASSERT(filter_test_run(1.0f, steps[i].frequency));
        }
    }
    PASS();
}

/* @verifies nffwfun-calc-8@1 */
TEST filter_test_bad_const(
    void)
{
    static const struct {
        const char *line;
        const char *reason;
    } bad[] = {
        {"mod f lowpass_f %s @v 0\n", "Bad cutoff, need > 0"},
        {"mod f highpass_f %s @v -5\n", "Bad cutoff, need > 0"},
        {"mod f notch_f %s @v 0 30\n", "Bad frequency, need > 0"},
        {"mod f notch_f %s @v 200 0\n", "Bad width, need > 0"},
        {"mod f bandpass_coef_f %s @w -30 50\n", "Bad width, need > 0"},
        {"mod f lowpass2_coef_f %s @w 0\n", "Bad min, need > 0"},
    };
    char stage[16];
    char sched[20];
    char line[128];
    size_t i;

    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        snprintf(stage, sizeof(stage), "b%d", (int) i);
        snprintf(sched, sizeof(sched), "%s_s", stage);
        snprintf(line, sizeof(line), bad[i].line, sched);
        ASSERT_EQm(bad[i].line, -1, filter_test_load(stage, line));
        ASSERT_EQ(IDENTITY_LOAD_STOP_CONFIG, identity_get_load_state());
        ASSERT_STR_EQ(bad[i].reason, identity_get_load_reason());
    }
    PASS();
}

/* A node with one constant at %g, behind the schedule, and the word for the constant in an error */
typedef struct {
    const char *line;
    const char *what;
} filter_test_const_t;

static const filter_test_const_t filter_test_consts[] = {
    {"lowpass_f %s @v %.6g", "Cutoff"},
    {"highpass_f %s @v %.6g", "Cutoff"},
    {"lowpass2_f %s @v %.6g", "Cutoff"},
    {"notch_f %s @v %.6g 30", "Frequency"},
    {"notch_f %s @v 200 %.6g", "Width"},
    {"bandpass_f %s @v %.6g 30", "Frequency"},
    {"bandpass_f %s @v 200 %.6g", "Width"},
    {"lowpass_coef_f %s @w %.6g", "Min"},
    {"highpass_coef_f %s @w %.6g", "Min"},
    {"lowpass2_coef_f %s @w %.6g", "Min"},
    {"notch_coef_f %s @w 30 %.6g", "Min"},
    {"notch_coef_f %s @w %.6g 50", "Width"},
    {"bandpass_coef_f %s @w 30 %.6g", "Min"},
    {"bandpass_coef_f %s @w %.6g 50", "Width"},
    {"der_f %s @v %.6g", "Cutoff"},
};
#define FILTER_TEST_CONSTS (sizeof(filter_test_consts) / sizeof(filter_test_consts[0]))

/* The rates of the schedules, the one of a gyro and a slow one */
static const int filter_test_rates[] = {8000, 250};

/* The limits as an angle per run, FILTER_COEF_ANGLE_MIN and FILTER_COEF_ANGLE_MAX, and values just beside them */
#define FILTER_TEST_LOW_BAD   0.9999e-4f
#define FILTER_TEST_LOW_GOOD  1.0001e-4f
#define FILTER_TEST_HIGH_GOOD 2.82740f
#define FILTER_TEST_HIGH_BAD  2.82747f

/**
 * Loads a stage with a schedule of the rate and the node of each entry from first to last, each constant at the angle
 */
static int filter_test_load_consts(
    const char *stage,
    int rate,
    float angle,
    size_t first,
    size_t last)
{
    char cfg[1024];
    size_t i;
    int len;

    len = snprintf(
        cfg,
        sizeof(cfg),
        "begin %s 0.1\nsch %s 0\nmod - sch_manual %s %d\nvar v float 0\nvar w float 0\n",
        stage,
        stage,
        stage,
        rate);
    for (i = first; i <= last; i++) {
        len += snprintf(&cfg[len], sizeof(cfg) - len, "mod n%d ", (int) i);
        len += snprintf(&cfg[len], sizeof(cfg) - len, filter_test_consts[i].line, stage, (double) (angle * rate));
        len += snprintf(&cfg[len], sizeof(cfg) - len, "\n");
    }
    snprintf(&cfg[len], sizeof(cfg) - len, "end %s\n", stage);
    return test_disk_load(cfg, strlen(cfg));
}

/* @verifies nffwfun-calc-8@1 */
TEST filter_test_limits_good(
    void)
{
    char stage[16];
    size_t rate;

    for (rate = 0; rate < 2; rate++) {
        snprintf(stage, sizeof(stage), "gl%d", (int) rate);
        ASSERT_EQm(
            identity_get_load_reason(),
            0,
            filter_test_load_consts(stage, filter_test_rates[rate], FILTER_TEST_LOW_GOOD, 0, FILTER_TEST_CONSTS - 1));
        snprintf(stage, sizeof(stage), "gh%d", (int) rate);
        ASSERT_EQm(
            identity_get_load_reason(),
            0,
            filter_test_load_consts(stage, filter_test_rates[rate], FILTER_TEST_HIGH_GOOD, 0, FILTER_TEST_CONSTS - 1));
    }
    PASS();
}

/**
 * Each start checks the schedules of the failed loads before as well, the newest first: the reason names the schedule
 *
 * @verifies nffwfun-calc-8@1
 */
TEST filter_test_limits_bad(
    void)
{
    char expected[IDENTITY_REASON_SIZE];
    char stage[16];
    uint32_t line;
    size_t rate;
    size_t i;
    int high;

    for (rate = 0; rate < 2; rate++) {
        for (i = 0; i < FILTER_TEST_CONSTS; i++) {
            for (high = 0; high < 2; high++) {
                snprintf(stage, sizeof(stage), "x%d_%d_%d", (int) rate, (int) i, high);
                snprintf(
                    expected,
                    sizeof(expected),
                    "%s too %s, sch %s",
                    filter_test_consts[i].what,
                    high ? "high" : "low",
                    stage);
                ASSERT_EQ(
                    -1,
                    filter_test_load_consts(
                        stage, filter_test_rates[rate], high ? FILTER_TEST_HIGH_BAD : FILTER_TEST_LOW_BAD, i, i));
                ASSERT_STR_EQ(expected, identity_get_load_reason());
                /* The `mod` line of the filter */
                ASSERT(identity_get_load_path(&line) != NULL);
                ASSERT_EQ_FMT(6, line, "%u");
            }
        }
    }
    PASS();
}

SUITE(filter_test_suite)
{
    size_t i;

    for (i = 0; i < FILTER_TEST_FILTERS; i++) {
        RUN_TESTp(filter_test_same, &filter_test_filters[i]);
        RUN_TESTp(filter_test_frequency, &filter_test_filters[i]);
    }
    RUN_TESTp(filter_test_too_large, &filter_test_filters[FILTER_TEST_NOTCH]);
    RUN_TESTp(filter_test_too_large, &filter_test_filters[FILTER_TEST_BANDPASS]);
    RUN_TEST(filter_test_limits_good);
    /* Last: each failed load leaves a schedule that stops every later stage */
    RUN_TEST(filter_test_limits_bad);
    RUN_TEST(filter_test_bad_const);
}

GREATEST_MAIN_DEFS();

static void filter_test_task(
    void *storage)
{
    if (!test_disk_start()) {
        fprintf(stderr, "[test error]: Cannot set up\n");
        exit(EXIT_FAILURE);
    }
    RUN_SUITE(filter_test_suite);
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
    RTOS_TASK_SYSTEM(MAIN, NULL, filter_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
