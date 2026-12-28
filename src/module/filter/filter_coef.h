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
 * Coefficients of the filters in constant time: fixed polynomials in place of the functions of the math library, whose
 * time depends on the value. The fixed filters use them at the load and the `_coef_f` modules in each run, so both
 * filter alike.
 *
 * An angle is a frequency in rad/s times the period of the schedule, from FILTER_COEF_ANGLE_MIN to
 * FILTER_COEF_ANGLE_MAX.
 */

#pragma once

/* A smaller angle loses precision in 32-bit floats: from here on, a filter settles within 0.03 %, and the damping by
 * the width of a notch is far above the error of the polynomials */
#define FILTER_COEF_ANGLE_MIN 1e-4f

/* 0.45 of the rate of the schedule. The polynomials hold up to here, and the filters lose their meaning at 0.5 */
#define FILTER_COEF_ANGLE_MAX 2.8274334f

#define FILTER_COEF_LOWPASS2_SIZE 3
#define FILTER_COEF_ALLPASS_SIZE  4

/* Elements of the coefficients of allpass.h */
#define FILTER_COEF_ALLPASS_S 0
#define FILTER_COEF_ALLPASS_C 1
#define FILTER_COEF_ALLPASS_K 2
#define FILTER_COEF_ALLPASS_M 3

/**
 * Returns NULL for an angle within the limits, otherwise low or high; high for a NaN
 */
const char *filter_coef_check(
    float angle,
    const char *low,
    const char *high);

/**
 * Returns 1 - exp(-angle), the share of a change that a filter of first order takes in one run
 */
float filter_coef_first_order(float angle);

/**
 * Coefficients a1, a2 and a3 of the state variable filter of lowpass2.c, flat response (Butterworth)
 */
void filter_coef_lowpass2(
    float angle,
    float coef[FILTER_COEF_LOWPASS2_SIZE]);

/**
 * Sets the elements of the all-pass that depend on its center frequency: S = sin(angle), C = cos(angle)
 */
void filter_coef_allpass_center(
    float angle,
    float coef[FILTER_COEF_ALLPASS_SIZE]);

/**
 * Sets the elements of the all-pass that depend on its width. Not in constant time, for the load only
 */
void filter_coef_allpass_width(
    float angle,
    float coef[FILTER_COEF_ALLPASS_SIZE]);
