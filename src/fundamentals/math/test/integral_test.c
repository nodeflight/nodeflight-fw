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
 * Checks the sum of the integrators against the sum in double. These tests fail if a compiler removes the correction.
 */

#include "fundamentals/math/integral.h"

#include "greatest.h"

#include <float.h>
#include <math.h>

/* 999 s at 1 kHz of 1e-5 per second, from 0.4: each step is below the last digit of the sum */
TEST integral_test_small(
    void)
{
    const float step = 0.001f * 1e-5f;
    integral_t integral;
    float plain = 0.4f;
    int i;

    integral_set(&integral, 0.4f);
    for (i = 0; i < 999000; i++) {
        integral_add(&integral, step);
        plain += step;
    }
    ASSERT_EQ(0.4f, plain);
    ASSERT_IN_RANGE((double) 0.4f + (double) 999000 * (double) step, (double) integral.sum, 3e-8);

    for (i = 0; i < 999000; i++) {
        integral_add(&integral, -step);
    }
    ASSERT_IN_RANGE(0.4f, (double) integral.sum, 3e-8);
    PASS();
}

/* The error of one addition is exact, for a step smaller and larger than the sum, and of each sign */
TEST integral_test_exact(
    void)
{
    const float values[] = {1.0f, -1.0f, 1e-9f, -1e-9f, 0.3f, -0.7f, 1234.567f};
    const int count = sizeof(values) / sizeof(values[0]);
    integral_t integral;
    int i;
    int j;

    for (i = 0; i < count; i++) {
        for (j = 0; j < count; j++) {
            integral_set(&integral, values[i]);
            integral_add(&integral, values[j]);
            ASSERT_EQ(values[i] + values[j], integral.sum);
            ASSERT_EQ((double) values[i] + (double) values[j], (double) integral.sum + (double) integral.lost);
        }
    }
    PASS();
}

/* A sum that is not finite has no lost part, which would turn an infinity into a NaN with the next step */
TEST integral_test_not_finite(
    void)
{
    integral_t integral;

    integral_set(&integral, FLT_MAX);
    integral_add(&integral, FLT_MAX);
    ASSERT_EQ(INFINITY, integral.sum);
    ASSERT_EQ(0.0f, integral.lost);
    integral_add(&integral, 1.0f);
    ASSERT_EQ(INFINITY, integral.sum);
    integral_add(&integral, NAN);
    ASSERT(isnan(integral.sum));
    ASSERT_EQ(0.0f, integral.lost);
    integral_set(&integral, 2.0f);
    ASSERT_EQ(2.0f, integral.sum);
    PASS();
}

SUITE(integral_suite)
{
    RUN_TEST(integral_test_small);
    RUN_TEST(integral_test_exact);
    RUN_TEST(integral_test_not_finite);
}

GREATEST_MAIN_DEFS();

int main(
    int argc,
    char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(integral_suite);
    GREATEST_MAIN_END();
}
