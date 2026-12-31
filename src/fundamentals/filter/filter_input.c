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

#include "fundamentals/filter/filter_input.h"

#include "core/config.h"
#include "core/link.h"

int filter_input_frequency_request(
    filter_input_frequency_t *frequency,
    const char *link,
    float min)
{
    if (!filter_input_check_const(min, "min")) {
        return -1;
    }
    frequency->min = min;
    return lk_request(link, LK_TYPE_FLOAT, (const void **) &frequency->in);
}

void filter_input_frequency_init(
    filter_input_frequency_t *frequency,
    float period_sec)
{
    frequency->period_sec = period_sec;
    frequency->last = 0.0f;
}

bool filter_input_check_const(
    float value,
    const char *what)
{
    /* The negated compare rejects a NaN */
    if (!(value > 0.0f) || !filter_input_is_finite(value)) {
        cf_error("Bad %s, need > 0", what);
        return false;
    }
    return true;
}
