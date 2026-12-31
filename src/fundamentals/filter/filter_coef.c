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

#include "fundamentals/filter/filter_coef.h"

#include <math.h>
#include <stddef.h>

typedef struct filter_coef_half_s filter_coef_half_t;

/* Sine and cosine of half an angle */
struct filter_coef_half_s {
    float s;
    float c;
};

const char *filter_coef_check(
    float angle,
    const char *low,
    const char *high)
{
    if (angle < FILTER_COEF_ANGLE_MIN) {
        return low;
    }
    /* The negated compare catches a NaN */
    return !(angle <= FILTER_COEF_ANGLE_MAX) ? high : NULL;
}

/* Taylor series. With one term less in each, the notch loses up to 20 dB of depth near FILTER_COEF_ANGLE_MAX */
static inline filter_coef_half_t filter_coef_half(
    float angle)
{
    float u = 0.5f * angle;
    float z = u * u;
    filter_coef_half_t half;

    half.s = 1.0f / 362880 + z * (-1.0f / 39916800);
    half.s = 1.0f / 120 + z * (-1.0f / 5040 + z * half.s);
    half.s = u * (1.0f + z * (-1.0f / 6 + z * half.s));

    half.c = -1.0f / 3628800 + z * (1.0f / 479001600);
    half.c = -1.0f / 720 + z * (1.0f / 40320 + z * half.c);
    half.c = 1.0f + z * (-0.5f + z * (1.0f / 24 + z * half.c));
    return half;
}

float filter_coef_first_order(
    float angle)
{
    /* The series converges fast for an eighth of the angle. Without the 1 in the sum, a small angle keeps its precision
     * */
    float y = 0.125f * angle;
    float e = -1.0f / 24 + y * (1.0f / 120 + y * (-1.0f / 720));

    e = y * (1.0f + y * (-0.5f + y * (1.0f / 6 + y * e)));

    /* 1 - (1 - e)^2 is the value for twice the angle */
    e = e * (2.0f - e);
    e = e * (2.0f - e);
    return e * (2.0f - e);
}

void filter_coef_lowpass2(
    float angle,
    float coef[FILTER_COEF_LOWPASS2_SIZE])
{
    /*
     * With g = tan(angle / 2) and d = sqrt(2): a1 = 1 / (1 + g (g + d)), a2 = g a1 and a3 = g a2. The cosine of the
     * tangent cancels, which leaves a divisor from 1 to 1.71
     */
    filter_coef_half_t half = filter_coef_half(angle);
    float sc = half.s * half.c;
    float q = 1.0f / (1.0f + (float) M_SQRT2 * sc);

    coef[0] = half.c * half.c * q;
    coef[1] = sc * q;
    coef[2] = half.s * half.s * q;
}

void filter_coef_allpass_center(
    float angle,
    float coef[FILTER_COEF_ALLPASS_SIZE])
{
    filter_coef_half_t half = filter_coef_half(angle);
    float s2 = 2.0f * half.s;

    coef[FILTER_COEF_ALLPASS_S] = s2 * half.c;
    coef[FILTER_COEF_ALLPASS_C] = 1.0f - s2 * half.s;
}

void filter_coef_allpass_width(
    float angle,
    float coef[FILTER_COEF_ALLPASS_SIZE])
{
    float b = tanf(0.5f * angle);

    coef[FILTER_COEF_ALLPASS_K] = (1.0f - b) / (1.0f + b);
    /* sqrt(1 - k^2), without its loss of precision for a k close to 1 */
    coef[FILTER_COEF_ALLPASS_M] = 2.0f * sqrtf(b) / (1.0f + b);
}
