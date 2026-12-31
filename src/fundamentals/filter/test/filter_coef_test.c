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
 * Checks the coefficients of filter_coef.c against the math library in double precision, the all-pass by its gain and
 * its state, and the start and the skipped values of the filters.
 */

#include "fundamentals/filter/allpass.h"
#include "fundamentals/filter/filter_coef.h"
#include "fundamentals/filter/first_order.h"
#include "lib/prng.h"

#include "greatest.h"

#include <math.h>

#define FILTER_COEF_TEST_STEPS 20000

/* The build takes constants without a suffix as float */
#define FILTER_COEF_TEST_PI  3.14159265358979323846L
#define FILTER_COEF_TEST_SQ2 1.41421356237309504880L

/* An angle within the limits, in equal steps of its logarithm */
static float filter_coef_test_angle(
    int i,
    int steps)
{
    double ratio = (double) FILTER_COEF_ANGLE_MAX / (double) FILTER_COEF_ANGLE_MIN;

    return fminf((float) ((double) FILTER_COEF_ANGLE_MIN * pow(ratio, (double) i / steps)), FILTER_COEF_ANGLE_MAX);
}

/* The error of a value, relative to the expected one or absolute */
static float filter_coef_test_rel(
    double expected,
    float value)
{
    return (float) (fabs((double) value - expected) / expected);
}

static float filter_coef_test_abs(
    double expected,
    float value)
{
    return (float) fabs((double) value - expected);
}

TEST filter_coef_test_functions(
    void)
{
    const double sq2 = (double) FILTER_COEF_TEST_SQ2;
    int i;

    for (i = 0; i <= FILTER_COEF_TEST_STEPS; i++) {
        float angle = filter_coef_test_angle(i, FILTER_COEF_TEST_STEPS);
        float lp2[FILTER_COEF_LOWPASS2_SIZE];
        float all[FILTER_COEF_ALLPASS_SIZE];
        double x = (double) angle;
        double g = tan(x / 2);
        double a1 = 1 / (1 + g * (g + sq2));

        ASSERT(filter_coef_test_rel(-expm1(-x), filter_coef_first_order(angle)) < 5e-7f);
        filter_coef_lowpass2(angle, lp2);
        ASSERT(filter_coef_test_rel(a1, lp2[0]) < 3e-6f);
        ASSERT(filter_coef_test_rel(g * a1, lp2[1]) < 3e-6f);
        ASSERT(filter_coef_test_rel(g * g * a1, lp2[2]) < 3e-6f);
        filter_coef_allpass_center(angle, all);
        ASSERT(filter_coef_test_abs(sin(x), all[FILTER_COEF_ALLPASS_S]) < 7e-7f);
        ASSERT(filter_coef_test_abs(cos(x), all[FILTER_COEF_ALLPASS_C]) < 7e-7f);
        filter_coef_allpass_width(angle, all);
        ASSERT(filter_coef_test_abs((1 - g) / (1 + g), all[FILTER_COEF_ALLPASS_K]) < 3e-7f);
        ASSERT(filter_coef_test_abs(2 * sqrt(g) / (1 + g), all[FILTER_COEF_ALLPASS_M]) < 3e-7f);
    }
    PASS();
}

TEST filter_coef_test_check(
    void)
{
    static const char low[] = "low";
    static const char high[] = "high";

    ASSERT_EQ(low, filter_coef_check(0.0f, low, high));
    ASSERT_EQ(low, filter_coef_check(-1.0f, low, high));
    ASSERT_EQ(low, filter_coef_check(0.99e-4f, low, high));
    ASSERT_EQ(NULL, filter_coef_check(FILTER_COEF_ANGLE_MIN, low, high));
    ASSERT_EQ(NULL, filter_coef_check(FILTER_COEF_ANGLE_MAX, low, high));
    ASSERT_EQ(high, filter_coef_check(2.83f, low, high));
    ASSERT_EQ(high, filter_coef_check(INFINITY, low, high));
    ASSERT_EQ(high, filter_coef_check(NAN, low, high));
    PASS();
}

/* Largest output of the notch over the last periods of a settled sine of amplitude 1 */
static float filter_coef_test_notch_gain(
    const float *coef,
    double angle,
    int runs)
{
    allpass_t filter = {.state = ALLPASS_STATE_RUN};
    float peak = 0.0f;
    float all = 0.0f;
    int i;

    for (i = 0; i < runs; i++) {
        float in = (float) sin(fmod(angle * i, (double) (2 * FILTER_COEF_TEST_PI)));

        allpass_run(&filter, coef, in, &all);
        if (i > runs - runs / 4) {
            peak = fmaxf(peak, fabsf(0.5f * (in + all)));
        }
    }
    return peak;
}

TEST filter_coef_test_notch(
    void)
{
    /* 100, 1000 and 3000 Hz at 8000 runs per second, width 20 Hz */
    static const float centers[] = {0.0785398f, 0.785398f, 2.35619f};
    static const float width = 0.0157079633f;
    float coef[FILTER_COEF_ALLPASS_SIZE];
    size_t i;

    filter_coef_allpass_width(width, coef);
    for (i = 0; i < sizeof(centers) / sizeof(centers[0]); i++) {
        double center = (double) centers[i];
        /* At -3 dB: tan(width / 2) sin(x) = |cos(x) - cos(center)|, solved for the upper edge by bisection */
        double from = center;
        double to = (double) FILTER_COEF_TEST_PI;
        int n;

        for (n = 0; n < 60; n++) {
            double x = (from + to) / 2;

            if (cos(center) - cos(x) < tan((double) width / 2) * sin(x)) {
                from = x;
            } else {
                to = x;
            }
        }
        filter_coef_allpass_center(centers[i], coef);
        ASSERT(filter_coef_test_notch_gain(coef, center, 40000) < 1e-4f);
        ASSERT_IN_RANGE(0.70711f, filter_coef_test_notch_gain(coef, from, 40000), 2e-3f);
        /* Far from the center */
        ASSERT_IN_RANGE(1.0f, filter_coef_test_notch_gain(coef, center / 3, 40000), 0.02f);
    }
    PASS();
}

/* The center jumps in every run: the usual biquad grows without limit here */
TEST filter_coef_test_notch_jumps(
    void)
{
    float coef[FILTER_COEF_ALLPASS_SIZE];
    allpass_t filter = {.state = ALLPASS_STATE_RUN};
    float peak = 0.0f;
    float all = 0.0f;
    prng_t prng;
    int i;

    prng_init(&prng, 1);
    filter_coef_allpass_width(0.0157f, coef);
    for (i = 0; i < 1000000; i++) {
        float center = 0.0785f + 0.7f * (float) (prng_get(&prng) >> 8) / (float) (1 << 24);
        float in = -1.0f + 2.0f * (float) (prng_get(&prng) >> 8) / (float) (1 << 24);

        filter_coef_allpass_center(center, coef);
        ASSERT(allpass_run(&filter, coef, in, &all));
        peak = fmaxf(peak, fabsf(all));
    }
    ASSERT(peak < 2.0f);
    PASS();
}

/* Without an input, the state shrinks at each center, also for the narrowest width */
TEST filter_coef_test_damping(
    void)
{
    float coef[FILTER_COEF_ALLPASS_SIZE];
    float all;
    int n;
    int i;

    filter_coef_allpass_width(FILTER_COEF_ANGLE_MIN, coef);
    for (n = 0; n <= 40; n++) {
        allpass_t filter = {.state = ALLPASS_STATE_RUN, .u.run = {.s1 = 1.0f}};

        filter_coef_allpass_center(filter_coef_test_angle(n, 40), coef);
        for (i = 0; i < 200000; i++) {
            allpass_run(&filter, coef, 0.0f, &all);
        }
        ASSERT(hypotf(filter.u.run.s1, filter.u.run.s2) < 0.99f);
    }
    PASS();
}

TEST filter_coef_test_allpass_start(
    void)
{
    static const float centers[] = {FILTER_COEF_ANGLE_MIN, 0.0785398f, FILTER_COEF_ANGLE_MAX};
    float coef[FILTER_COEF_ALLPASS_SIZE];
    size_t n;
    int i;

    filter_coef_allpass_width(0.0157f, coef);
    for (n = 0; n < sizeof(centers) / sizeof(centers[0]); n++) {
        allpass_t filter = {0};
        allpass_start_t start;
        float all = 0.0f;

        filter_coef_allpass_center(centers[n], coef);
        start = allpass_get_start(coef);
        allpass_start(&filter, &start, NAN);
        ASSERT_EQ(ALLPASS_STATE_START, filter.state);
        allpass_start(&filter, &start, 9.81f);
        for (i = 0; i < 10000; i++) {
            ASSERT(allpass_run(&filter, coef, 9.81f, &all));
            ASSERT_IN_RANGE(9.81f, all, 9.81f * 3e-4f);
        }
    }
    PASS();
}

TEST filter_coef_test_first_order(
    void)
{
    first_order_t filter = {0};
    float coef = filter_coef_first_order(0.1f);
    float low = 0.0f;
    float high = 0.0f;
    int i;

    /* Skipped before the start too */
    first_order_run(&filter, coef, NAN, &low, &high);
    ASSERT_EQ(FIRST_ORDER_STATE_START, filter.state);
    first_order_run(&filter, coef, 2.0f, &low, &high);
    ASSERT_EQ(2.0f, low);
    ASSERT_EQ(0.0f, high);
    /* The step response is exp(-angle n) */
    for (i = 1; i <= 50; i++) {
        first_order_run(&filter, coef, 3.0f, &low, &high);
        ASSERT_IN_RANGE(3.0f - expf(-0.1f * (float) i), low, 2e-6f);
        ASSERT_IN_RANGE(expf(-0.1f * (float) i), high, 2e-6f);
    }
    first_order_run(&filter, coef, INFINITY, &low, &high);
    ASSERT_IN_RANGE(3.0f, low, 0.01f);
    /* A difference that overflows is skipped, the next value counts */
    filter.u.run.low = -3e38f;
    first_order_run(&filter, coef, 3e38f, &low, &high);
    ASSERT_EQ(-3e38f, filter.u.run.low);
    PASS();
}

SUITE(filter_coef_test_suite)
{
    RUN_TEST(filter_coef_test_functions);
    RUN_TEST(filter_coef_test_check);
    RUN_TEST(filter_coef_test_notch);
    RUN_TEST(filter_coef_test_notch_jumps);
    RUN_TEST(filter_coef_test_damping);
    RUN_TEST(filter_coef_test_allpass_start);
    RUN_TEST(filter_coef_test_first_order);
}

GREATEST_MAIN_DEFS();

int main(
    int argc,
    char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(filter_coef_test_suite);
    GREATEST_MAIN_END();
}
