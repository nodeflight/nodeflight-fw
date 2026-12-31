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
 * Values that a filter reads from links: the finite check of its signal, and the frequency of a `_coef_f` module.
 */

#pragma once

#include "fundamentals/filter/filter_coef.h"

#include <float.h>
#include <math.h>
#include <stdbool.h>

typedef struct filter_input_frequency_s filter_input_frequency_t;

struct filter_input_frequency_s {
    const float *in;
    float period_sec;
    /* In rad/s, above 0 */
    float min;
    /* The last finite value at in, without the limits */
    float last;
};

/* False for a NaN too */
static inline bool filter_input_is_finite(
    float value)
{
    return fabsf(value) <= FLT_MAX;
}

/**
 * Requests the link of the frequency; min is checked for a finite value above 0
 *
 * @return 0, or -1 after reporting the reason
 */
int filter_input_frequency_request(
    filter_input_frequency_t *frequency,
    const char *link,
    float min);

/**
 * Sets the period. Until the first finite value at the link, the frequency is min
 */
void filter_input_frequency_init(
    filter_input_frequency_t *frequency,
    float period_sec);

/**
 * Returns the angle of the frequency in this run, within min and FILTER_COEF_ANGLE_MAX
 *
 * A value that is not finite counts as the last finite one, so each run has the same operations.
 */
static inline float filter_input_frequency_angle(
    filter_input_frequency_t *frequency)
{
    float value = *frequency->in;
    float angle;

    value = filter_input_is_finite(value) ? value : frequency->last;
    frequency->last = value;
    value = value > frequency->min ? value : frequency->min;
    angle = value * frequency->period_sec;
    return angle < FILTER_COEF_ANGLE_MAX ? angle : FILTER_COEF_ANGLE_MAX;
}

/**
 * Returns whether a constant of a `mod` line is finite and above 0, and reports `Bad <what>, need > 0` otherwise
 */
bool filter_input_check_const(
    float value,
    const char *what);
