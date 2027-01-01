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

#include "target/driver_test/pulse_check.h"

static bool pulse_check_is_near(
    uint32_t width_ns,
    uint32_t expected_ns,
    uint32_t tolerance_ns)
{
    uint32_t difference_ns = width_ns > expected_ns ? width_ns - expected_ns : expected_ns - width_ns;

    return difference_ns <= tolerance_ns;
}

static void pulse_check_add_pulse(
    pulse_check_result_t *result,
    uint32_t width_ns,
    const pulse_check_widths_t *widths)
{
    if (pulse_check_is_near(width_ns, widths->first_ns, widths->tolerance_ns)) {
        result->first++;
    } else if (pulse_check_is_near(width_ns, widths->second_ns, widths->tolerance_ns)) {
        result->second++;
        if (result->pulses < 32) {
            result->bits |= UINT32_C(1) << result->pulses;
        }
    } else {
        result->other++;
    }
    result->pulses++;
}

void pulse_check_compare(
    const pulse_check_edge_t *edges,
    int32_t count,
    const pulse_check_widths_t *widths,
    pulse_check_result_t *result)
{
    uint32_t first_start_ns = 0;
    uint32_t start_ns = 0;
    int32_t starts = 0;
    int32_t i;

    *result = (pulse_check_result_t) {0};
    for (i = 0; i < count; i++) {
        if (i > 0 && edges[i].active == edges[i - 1].active) {
            result->other++;
        }
        if (edges[i].active) {
            uint32_t period_ns = edges[i].time_ns - start_ns;

            if (starts == 0) {
                first_start_ns = edges[i].time_ns;
            } else {
                if (starts == 1 || period_ns < result->period_min_ns) {
                    result->period_min_ns = period_ns;
                }
                if (period_ns > result->period_max_ns) {
                    result->period_max_ns = period_ns;
                }
            }
            start_ns = edges[i].time_ns;
            starts++;
        } else if (i > 0 && edges[i - 1].active) {
            pulse_check_add_pulse(result, edges[i].time_ns - start_ns, widths);
        }
    }
    if (starts > 1) {
        result->period_mean_ns = (start_ns - first_start_ns) / (uint32_t) (starts - 1);
    }
}
