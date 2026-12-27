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
 * Checks the filtered derivative of derivative.c: ramp, step, start, values that are not finite, and the noise against
 * its calculated standard deviation.
 */

#include "module/math/derivative.h"
#include "lib/prng.h"

#include "greatest.h"

#include <float.h>
#include <math.h>
#include <stdint.h>

#define DERIVATIVE_TEST_NOISE_RUNS 100000

typedef struct derivative_test_noise_s {
    float rate_hz;
    float cutoff;
    /* Standard deviation of the output for one of 0.01 at the input, and the output after a step of 1 */
    float noise;
    float step;
} derivative_test_noise_t;

/* Calculated: noise = 0.01 a sqrt(2 / (2 - a)) / period and step = a / period, with a = 1 - exp(-2 pi cutoff period) */
static const derivative_test_noise_t derivative_test_noises[] = {
    {1000.0f, 20.0f, 1.217f, 118.1f},
    {1000.0f, 50.0f, 2.898f, 269.6f},
    {1000.0f, 100.0f, 5.328f, 466.5f},
    {8000.0f, 100.0f, 6.160f, 604.3f},
};

/* Normally distributed with a standard deviation of 1, by the sum of 12 uniform numbers */
static float derivative_test_gauss(
    prng_t *prng)
{
    float sum = -6.0f;
    int i;

    for (i = 0; i < 12; i++) {
        sum += (float) (prng_get(prng) >> 8) / (float) (1 << 24);
    }
    return sum;
}

/* The slope, after the filter has settled, from a start value that is not 0 */
TEST derivative_test_ramp(
    void)
{
    derivative_t der;
    float out = 1.0f;
    int i;

    derivative_init(&der, 0.001f, 20.0f);
    for (i = 0; i < 1000; i++) {
        out = derivative_run(&der, 5.0f + 3.0f * (float) i * 0.001f, out);
        if (i == 0) {
            ASSERT_EQ(0.0f, out);
        }
        ASSERT(out >= 0.0f && out < 3.02f);
    }
    ASSERT_IN_RANGE(3.0f, out, 0.02f);
    PASS();
}

/* A step decays by 1 - a in each run and the outputs add up to its height */
TEST derivative_test_step(
    const derivative_test_noise_t *test)
{
    derivative_t der;
    float period = 1.0f / test->rate_hz;
    float decay = 1.0f - test->step * period;
    float first;
    float out;
    float sum;
    int i;

    derivative_init(&der, period, test->cutoff);
    ASSERT_EQ(0.0f, derivative_run(&der, 2.0f, 1.0f));
    ASSERT_EQ(0.0f, derivative_run(&der, 2.0f, 1.0f));
    first = derivative_run(&der, 3.0f, 0.0f);
    ASSERT_IN_RANGE(test->step, first, 0.001f * test->step);
    out = derivative_run(&der, 3.0f, first);
    ASSERT_IN_RANGE(first * decay, out, 0.001f * first);
    sum = first + out;
    for (i = 0; i < 2000; i++) {
        out = derivative_run(&der, 3.0f, out);
        sum += out;
    }
    ASSERT_IN_RANGE(1.0f, sum * period, 0.001f);
    ASSERT_IN_RANGE(0.0f, out, 0.01f);
    PASS();
}

TEST derivative_test_noise(
    const derivative_test_noise_t *test)
{
    derivative_t der;
    prng_t prng;
    double sum = 0.0;
    double square = 0.0;
    double mean;
    float out = 0.0f;
    int i;

    prng_init(&prng, 1);
    derivative_init(&der, 1.0f / test->rate_hz, test->cutoff);
    for (i = 0; i < DERIVATIVE_TEST_NOISE_RUNS; i++) {
        out = derivative_run(&der, 0.01f * derivative_test_gauss(&prng), out);
        sum += (double) out;
        square += (double) out * (double) out;
    }
    mean = sum / DERIVATIVE_TEST_NOISE_RUNS;
    ASSERT_IN_RANGE(test->noise, (float) sqrt(square / DERIVATIVE_TEST_NOISE_RUNS - mean * mean), 0.03f * test->noise);
    PASS();
}

/* Beyond the rate of the schedule, up to infinity, the plain difference */
TEST derivative_test_high_cutoff(
    void)
{
    static const float cutoffs[] = {1e6f, FLT_MAX, INFINITY};
    derivative_t der;
    int i;

    for (i = 0; i < (int) (sizeof(cutoffs) / sizeof(cutoffs[0])); i++) {
        derivative_init(&der, 0.001f, cutoffs[i]);
        derivative_run(&der, 1.0f, 0.0f);
        ASSERT_IN_RANGE(1000.0f, derivative_run(&der, 2.0f, 0.0f), 0.01f);
        ASSERT_IN_RANGE(0.0f, derivative_run(&der, 2.0f, 0.0f), 0.01f);
    }
    PASS();
}

/* The run is skipped: the output holds, and the next run continues from the filtered value before */
TEST derivative_test_not_finite(
    void)
{
    static const float values[] = {NAN, INFINITY, -INFINITY};
    derivative_t der;
    int i;

    derivative_init(&der, 0.001f, 20.0f);
    ASSERT_EQ(7.0f, derivative_run(&der, NAN, 7.0f));
    ASSERT_EQ(0.0f, derivative_run(&der, 1.0f, 7.0f));
    for (i = 0; i < (int) (sizeof(values) / sizeof(values[0])); i++) {
        ASSERT_EQ(7.0f, derivative_run(&der, values[i], 7.0f));
        ASSERT_EQ(0.0f, derivative_run(&der, 1.0f, 7.0f));
    }

    /* The difference overflows; the filter continues at the new value */
    derivative_run(&der, FLT_MAX, 0.0f);
    ASSERT_EQ(7.0f, derivative_run(&der, -FLT_MAX, 7.0f));
    ASSERT_EQ(0.0f, derivative_run(&der, -FLT_MAX, 7.0f));
    PASS();
}

SUITE(derivative_suite)
{
    int i;

    RUN_TEST(derivative_test_ramp);
    for (i = 0; i < (int) (sizeof(derivative_test_noises) / sizeof(derivative_test_noises[0])); i++) {
        RUN_TEST1(derivative_test_step, &derivative_test_noises[i]);
        RUN_TEST1(derivative_test_noise, &derivative_test_noises[i]);
    }
    RUN_TEST(derivative_test_high_cutoff);
    RUN_TEST(derivative_test_not_finite);
}

GREATEST_MAIN_DEFS();

int main(
    int argc,
    char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(derivative_suite);
    GREATEST_MAIN_END();
}
