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

#include "module/math/derivative.h"

#include <float.h>
#include <math.h>
#include <stdbool.h>

static bool derivative_is_finite(
    float value)
{
    /* False for a NaN too */
    return fabsf(value) <= FLT_MAX;
}

void derivative_init(
    derivative_t *der,
    float period_sec,
    float cutoff)
{
    der->period_sec = period_sec;
    /* 1 - exp(-x), without the loss of precision for a small x. Between 0 and 1 for each cut-off frequency, so the
     * filter is stable */
    der->alpha = -expm1f(-2.0f * (float) M_PI * cutoff * period_sec);
    der->state = DERIVATIVE_STATE_START;
}

float derivative_run(
    derivative_t *der,
    float in,
    float last)
{
    float step;
    float out;

    /* One such value would stay in the filter for ever */
    if (!derivative_is_finite(in)) {
        return last;
    }
    if (der->state == DERIVATIVE_STATE_START) {
        der->state = DERIVATIVE_STATE_RUN;
        der->u.run.filtered = in;
        return 0.0f;
    }

    /* The change of the filtered value, not the difference of two filtered values: that loses precision */
    step = der->alpha * (in - der->u.run.filtered);
    out = step / der->period_sec;
    if (!derivative_is_finite(out)) {
        der->u.run.filtered = in;
        return last;
    }
    der->u.run.filtered += step;
    return out;
}
