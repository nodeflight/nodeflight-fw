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
 * The filtered derivative of der_f. A plain difference multiplies noise by the rate of the schedule, so the value
 * passes a low-pass of first order before, and the output is the change of the filtered value per second.
 */

#pragma once

typedef struct derivative_s derivative_t;

typedef enum derivative_state_e {
    /* No value yet */
    DERIVATIVE_STATE_START = 0,
    DERIVATIVE_STATE_RUN
} derivative_state_t;

struct derivative_s {
    float period_sec;
    /* The part of a change of the value that the filter takes in one run, 0 to 1 */
    float alpha;

    derivative_state_t state;
    union {
        /* DERIVATIVE_STATE_RUN */
        struct {
            float filtered;
        } run;
    } u;
};

/**
 * Starts without a value: the next derivative_run() gives 0
 *
 * @param cutoff cut-off frequency of the low-pass in rad/s, within the limits of filter_coef.h
 */
void derivative_init(
    derivative_t *der,
    float period_sec,
    float cutoff);

/**
 * Takes the value of a run and returns the derivative
 *
 * @param last derivative of the previous run, returned for a value that is not finite, or whose derivative is not
 */
float derivative_run(
    derivative_t *der,
    float in,
    float last);
