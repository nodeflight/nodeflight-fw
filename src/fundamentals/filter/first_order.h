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
 * The filter of first order of lowpass.c and highpass.c. The state follows the input: it is the low-pass, and the rest
 * is the high-pass.
 */

#pragma once

#include "fundamentals/filter/filter_input.h"

typedef struct first_order_s first_order_t;

typedef enum first_order_state_e {
    /* No finite value yet */
    FIRST_ORDER_STATE_START = 0,
    FIRST_ORDER_STATE_RUN
} first_order_state_t;

struct first_order_s {
    first_order_state_t state;
    union {
        /* FIRST_ORDER_STATE_RUN */
        struct {
            float low;
        } run;
    } u;
};

/**
 * Takes the value of a run; the first finite one sets the state
 *
 * @param coef filter_coef_first_order() of the cut-off frequency
 * @param low receives the low-pass, high the high-pass; both unchanged for a value that is not finite
 */
static inline void first_order_run(
    first_order_t *filter,
    float coef,
    float in,
    float *low,
    float *high)
{
    float next = in;
    float rest;

    if (filter->state == FIRST_ORDER_STATE_RUN) {
        next = filter->u.run.low + coef * (in - filter->u.run.low);
    }
    rest = in - next;
    /* An infinity or a NaN would stay in the state for ever. Also catches an overflow */
    if (!filter_input_is_finite(next) || !filter_input_is_finite(rest)) {
        return;
    }
    filter->state = FIRST_ORDER_STATE_RUN;
    filter->u.run.low = next;
    *low = next;
    *high = rest;
}
