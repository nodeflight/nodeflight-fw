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
 * The all-pass of notch.c and bandpass.c: its output has the amplitude of the input at every frequency, and is turned
 * by half a period at the center frequency. The mean of input and output is the notch, half of their difference the
 * band-pass.
 *
 * Each run is two rotations, one by the width and one by the frequency. A rotation keeps the energy of its values, so
 * the state cannot grow, however the frequency moves.
 */

#pragma once

#include "fundamentals/filter/filter_coef.h"
#include "fundamentals/filter/filter_input.h"

typedef struct allpass_s allpass_t;
typedef struct allpass_start_s allpass_start_t;

typedef enum allpass_state_e {
    /* No finite value yet, or none since the state became too large */
    ALLPASS_STATE_START = 0,
    ALLPASS_STATE_RUN
} allpass_state_t;

struct allpass_s {
    allpass_state_t state;
    union {
        /* ALLPASS_STATE_RUN */
        struct {
            float s1;
            float s2;
        } run;
    } u;
};

/* The settled state for a constant input of 1 */
struct allpass_start_s {
    float s1;
    float s2;
};

/**
 * Calculates the settled state for the coefficients, with two divisions
 */
static inline allpass_start_t allpass_get_start(
    const float coef[FILTER_COEF_ALLPASS_SIZE])
{
    allpass_start_t start;

    start.s2 = (1.0f - coef[FILTER_COEF_ALLPASS_K]) / coef[FILTER_COEF_ALLPASS_M];
    start.s1 = start.s2 * (1.0f + coef[FILTER_COEF_ALLPASS_C]) / coef[FILTER_COEF_ALLPASS_S];
    return start;
}

/**
 * Starts the filter as if its input had always been in; without effect for a value that is not finite
 */
static inline void allpass_start(
    allpass_t *filter,
    const allpass_start_t *start,
    float in)
{
    if (filter_input_is_finite(in)) {
        filter->state = ALLPASS_STATE_RUN;
        filter->u.run.s1 = start->s1 * in;
        filter->u.run.s2 = start->s2 * in;
    }
}

/**
 * Takes the value of a run of a started filter
 *
 * The state holds for a value that is not finite. A state that becomes too large, after values close to the limit of a
 * float, would do so again in each run: the next value starts the filter instead.
 *
 * @param all receives the output of the all-pass
 * @return whether the value and the output are finite
 */
static inline bool allpass_run(
    allpass_t *filter,
    const float coef[FILTER_COEF_ALLPASS_SIZE],
    float in,
    float *all)
{
    float s1 = filter->u.run.s1;
    float s2 = filter->u.run.s2;
    float turned = coef[FILTER_COEF_ALLPASS_M] * in - coef[FILTER_COEF_ALLPASS_K] * s2;
    float out = coef[FILTER_COEF_ALLPASS_K] * in + coef[FILTER_COEF_ALLPASS_M] * s2;
    float next1 = coef[FILTER_COEF_ALLPASS_S] * turned + coef[FILTER_COEF_ALLPASS_C] * s1;
    float next2 = coef[FILTER_COEF_ALLPASS_S] * s1 - coef[FILTER_COEF_ALLPASS_C] * turned;

    if (!filter_input_is_finite(in)) {
        return false;
    }
    if (!filter_input_is_finite(out) || !filter_input_is_finite(next1) || !filter_input_is_finite(next2)) {
        filter->state = ALLPASS_STATE_START;
        return false;
    }
    filter->u.run.s1 = next1;
    filter->u.run.s2 = next2;
    *all = out;
    return true;
}
